#include "utag_radio.h"
#include "utag_theme.h"
#include "utag_listview.h"

#include <algorithm>
#include <cstdlib>
#include <set>
#include <string>
#include <vector>

#include <winhttp.h>

#pragma comment(lib, "winhttp.lib")

// -----------------------------------------------------------------------------
// radio.net
//
// radio.net's web API (https://prod.radio-api.net), the one its own web site uses; it
// needs no key:
//
//   GET /stations/search?query=<text>&count=<n>&offset=<n>
//       answers { count, offset, playables: [ <station> ... ] }
//   GET /stations/details?stationIds=<station id>
//       answers the station with everything that is known about it, the stream
//       addresses included.
//
// A station has (the names the API is known to use; each one is optional here):
//   id (the slug, "radiohamburg"; older answers: "subdomain"), name, city, country,
//   region, genres [..], topics [..], language [..] / languages [..],
//   logo300x300 / logo175x175 / logo100x100 / logo44x44, website,
//   shortDescription / description,
//   streams [ { url, contentFormat, bitRate, streamStatus } ]  (older: streamUrls)
// A station's page is https://www.radio.net/s/<id>.
//
// The search answer may or may not carry the stream addresses. Stations found without
// one get it from /stations/details when they are imported (radionet_resolve_stations):
// only the stations that were selected cost a request.
//
// This file has the HTTPS requests (WinHTTP), the radio.net tab of the Search window and
// the name search that the All tab uses. Stations are imported through the same code as
// Radio Browser: a Radio Browser shaped station object (name, url, tags, favicon) plus
// the radio.net details.
// -----------------------------------------------------------------------------

namespace
{
    constexpr int kIdRnSearch = 1810;
    constexpr int kIdRnList = 1811;
    constexpr int kIdRnStatus = 1812;
    constexpr int kIdRnSearchButton = 1813;
    constexpr int kIdRnImport = 1814;

    // radio.net is asked for this many stations at a time, up to kTabMaxResults in the tab.
    constexpr size_t kPageSize = 50;
    constexpr size_t kTabMaxResults = 300;

    struct winhttp_handle
    {
        HINTERNET handle = nullptr;

        winhttp_handle() = default;
        explicit winhttp_handle(HINTERNET h) : handle(h) {}
        winhttp_handle(const winhttp_handle&) = delete;
        winhttp_handle& operator=(const winhttp_handle&) = delete;

        ~winhttp_handle()
        {
            if (handle != nullptr)
                WinHttpCloseHandle(handle);
        }

        bool valid() const { return handle != nullptr; }
    };

    std::string windows_error_text(const char* what)
    {
        return std::string(what) + " (Windows error " + std::to_string(GetLastError()) + ")";
    }

    std::string trim(const std::string& text)
    {
        const char* space = " \t\r\n";
        const size_t first = text.find_first_not_of(space);
        if (first == std::string::npos)
            return {};
        return text.substr(first, text.find_last_not_of(space) - first + 1);
    }

    std::wstring wide(const std::string& text)
    {
        try
        {
            return utf8_to_wide(text);
        }
        catch (...)
        {
            return {};
        }
    }

    // One HTTPS GET to prod.radio-api.net. `path` has the query string (already encoded).
    // Blocks until the answer is in; the timeouts keep it from hanging.
    bool radionet_get(const std::string& path, abort_callback& abort, std::string& response,
        std::string& error)
    {
        response.clear();

        HINTERNET sessionHandle = WinHttpOpen(L"foobar2000", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
            WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);

        if (sessionHandle == nullptr)
        {
            sessionHandle = WinHttpOpen(L"foobar2000", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        }

        winhttp_handle session(sessionHandle);
        if (!session.valid())
        {
            error = windows_error_text("could not start the connection");
            return false;
        }

        WinHttpSetTimeouts(session.handle, 10000, 10000, 20000, 30000);

        winhttp_handle connection(WinHttpConnect(session.handle, L"prod.radio-api.net",
            INTERNET_DEFAULT_HTTPS_PORT, 0));
        if (!connection.valid())
        {
            error = windows_error_text("could not connect to radio.net");
            return false;
        }

        winhttp_handle request(WinHttpOpenRequest(connection.handle, L"GET", wide(path).c_str(),
            nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE));
        if (!request.valid())
        {
            error = windows_error_text("could not open the request");
            return false;
        }

        const wchar_t headers[] = L"Accept: application/json\r\n";

        abort.check();

        if (!WinHttpSendRequest(request.handle, headers, static_cast<DWORD>(-1),
            WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
            !WinHttpReceiveResponse(request.handle, nullptr))
        {
            error = windows_error_text("radio.net did not answer");
            return false;
        }

        DWORD status = 0;
        DWORD statusSize = sizeof(status);
        if (WinHttpQueryHeaders(request.handle,
            WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
            WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusSize, WINHTTP_NO_HEADER_INDEX) &&
            status != 200)
        {
            error = "radio.net answered HTTP " + std::to_string(status);
            return false;
        }

        for (;;)
        {
            abort.check();

            DWORD available = 0;
            if (!WinHttpQueryDataAvailable(request.handle, &available))
            {
                error = windows_error_text("the radio.net answer was interrupted");
                return false;
            }

            if (available == 0)
                break;

            std::string chunk(available, '\0');
            DWORD read = 0;
            if (!WinHttpReadData(request.handle, chunk.data(), available, &read))
            {
                error = windows_error_text("the radio.net answer was interrupted");
                return false;
            }

            response.append(chunk.data(), read);

            if (response.size() > 32u * 1024u * 1024u)
            {
                error = "the radio.net answer is too large";
                return false;
            }
        }

        return true;
    }

    // ---- reading stations ----------------------------------------------------------------

    // A string, or a number as text; else empty.
    std::string scalar_text(const json& value)
    {
        if (value.is_string())
            return trim(value.get<std::string>());
        if (value.is_number_integer())
            return std::to_string(value.get<long long>());
        return {};
    }

    std::string text_of(const json& object, const char* key)
    {
        const auto it = object.find(key);
        return it == object.end() ? std::string() : scalar_text(*it);
    }

    // The words of a list that is made of strings or of { name } objects, or of one string.
    std::vector<std::string> names_of(const json& object, const char* key)
    {
        std::vector<std::string> names;

        const auto it = object.find(key);
        if (it == object.end())
            return names;

        const auto add = [&](const json& entry)
        {
            std::string name = entry.is_object() ? text_of(entry, "name") : scalar_text(entry);
            if (!name.empty() && std::find(names.begin(), names.end(), name) == names.end())
                names.push_back(std::move(name));
        };

        if (it->is_array())
        {
            for (const json& entry : *it)
                add(entry);
        }
        else
        {
            add(*it);
        }

        return names;
    }

    std::string join(const std::vector<std::string>& words)
    {
        std::string text;
        for (const std::string& word : words)
        {
            if (!text.empty())
                text += ", ";
            text += word;
        }
        return text;
    }

    bool all_digits(const std::string& text)
    {
        return !text.empty() && text.find_first_not_of("0123456789") == std::string::npos;
    }

    bool is_http(const std::string& url)
    {
        return url.rfind("http://", 0) == 0 || url.rfind("https://", 0) == 0;
    }

    // "audio/mpeg" -> "MP3", "audio/aacp" -> "AAC", "application/ogg" -> "OGG".
    std::string codec_of(std::string format)
    {
        format = lowercase_ascii(trim(format));
        if (format.empty())
            return {};

        if (format.find("mpeg") != std::string::npos || format.find("mp3") != std::string::npos)
            return "MP3";
        if (format.find("aac") != std::string::npos)
            return "AAC";
        if (format.find("ogg") != std::string::npos || format.find("vorbis") != std::string::npos)
            return "OGG";
        if (format.find("opus") != std::string::npos)
            return "OPUS";
        if (format.find("flac") != std::string::npos)
            return "FLAC";

        const size_t slash = format.find('/');
        if (slash != std::string::npos)
            format.erase(0, slash + 1);

        for (char& c : format)
            if (c >= 'a' && c <= 'z')
                c = static_cast<char>(c - 'a' + 'A');

        return format;
    }

    int bitrate_of(const json& object)
    {
        for (const char* key : { "bitRate", "bitrate", "bit_rate" })
        {
            const auto it = object.find(key);
            if (it == object.end())
                continue;

            if (it->is_number() && it->get<double>() > 0)
                return static_cast<int>(it->get<double>());
            if (it->is_string())
                return (std::max)(0, atoi(it->get<std::string>().c_str()));
        }

        return 0;
    }

    // The stream address of a station: the first of its streams that is valid, else the
    // first one. The entries are objects ({ url, contentFormat, bitRate, streamStatus }) or
    // plain addresses.
    void read_stream(const json& item, radionet_hit& hit)
    {
        for (const char* key : { "streams", "streamUrls", "streamURLs" })
        {
            const auto list = item.find(key);
            if (list == item.end() || !list->is_array())
                continue;

            const json* best = nullptr;
            std::string bestUrl;

            for (const json& entry : *list)
            {
                std::string url;
                bool valid = true;

                if (entry.is_string())
                {
                    url = trim(entry.get<std::string>());
                }
                else if (entry.is_object())
                {
                    for (const char* urlKey : { "url", "streamUrl", "streamURL", "href" })
                    {
                        url = text_of(entry, urlKey);
                        if (!url.empty())
                            break;
                    }

                    const std::string status = lowercase_ascii(text_of(entry, "streamStatus"));
                    valid = status.empty() || status == "valid";
                }

                if (!is_http(url))
                    continue;

                if (best == nullptr && bestUrl.empty())
                {
                    best = entry.is_object() ? &entry : nullptr;
                    bestUrl = url;
                }

                if (valid)
                {
                    best = entry.is_object() ? &entry : nullptr;
                    bestUrl = url;
                    break;
                }
            }

            if (bestUrl.empty())
                continue;

            hit.url = bestUrl;

            if (best != nullptr)
            {
                for (const char* formatKey : { "contentFormat", "codec", "format", "mediaType" })
                {
                    hit.codec = codec_of(text_of(*best, formatKey));
                    if (!hit.codec.empty())
                        break;
                }

                hit.bitrate = bitrate_of(*best);
            }

            return;
        }
    }

    // Builds the Radio Browser shaped station object the importer turns into a .utag file.
    void build_station(radionet_hit& hit)
    {
        json station = json::object();
        station["name"] = hit.name;
        station["source"] = "radio.net";

        if (!hit.url.empty())
            station["url"] = hit.url;
        if (!hit.id.empty())
            station["radionet_id"] = hit.id; // used to look the stream address up
        if (!hit.genres.empty())
            station["tags"] = hit.genres; // comma separated: becomes the genre
        if (!hit.logo.empty())
            station["favicon"] = hit.logo;
        if (!hit.description.empty())
            station["description"] = hit.description;
        if (!hit.country.empty())
            station["country"] = hit.country;
        if (!hit.language.empty())
            station["language"] = hit.language;
        if (!hit.codec.empty())
            station["codec"] = hit.codec;
        if (hit.bitrate > 0)
            station["bitrate"] = hit.bitrate;

        // The station's own site when the answer has it, else its page on radio.net.
        if (!hit.website.empty())
            station["homepage"] = hit.website;
        else if (!hit.page.empty())
            station["homepage"] = hit.page;

        if (!hit.page.empty())
            station["directory_url"] = hit.page;

        hit.station = std::move(station);
    }

    // One station of an answer. False when it has no name or no id (nothing to import).
    bool read_station(const json& item, radionet_hit& hit)
    {
        if (!item.is_object())
            return false;

        hit = radionet_hit();

        hit.name = text_of(item, "name");

        hit.id = text_of(item, "id");
        if (hit.id.empty() || all_digits(hit.id))
        {
            for (const char* key : { "subdomain", "slug", "alias" })
            {
                const std::string slug = text_of(item, key);
                if (!slug.empty())
                {
                    hit.id = slug;
                    break;
                }
            }
        }

        if (hit.name.empty() || hit.id.empty())
            return false;

        if (!all_digits(hit.id))
            hit.page = "https://www.radio.net/s/" + hit.id;

        hit.city = text_of(item, "city");
        hit.country = text_of(item, "country");

        std::vector<std::string> genres = names_of(item, "genres");
        for (const std::string& topic : names_of(item, "topics"))
            if (std::find(genres.begin(), genres.end(), topic) == genres.end())
                genres.push_back(topic);
        hit.genres = join(genres);

        std::vector<std::string> languages = names_of(item, "language");
        if (languages.empty())
            languages = names_of(item, "languages");
        hit.language = join(languages);

        for (const char* key : { "logo300x300", "logo175x175", "logo100x100", "logo44x44", "logo" })
        {
            hit.logo = text_of(item, key);
            if (is_http(hit.logo))
                break;
            hit.logo.clear();
        }

        hit.website = text_of(item, "website");
        if (!is_http(hit.website))
            hit.website.clear();

        hit.description = text_of(item, "shortDescription");
        if (hit.description.empty())
            hit.description = text_of(item, "description");

        read_stream(item, hit);
        build_station(hit);
        return true;
    }

    // The stations of an answer: a list, or an object with a list under "playables" (the
    // search), "stations" or "results", or a single station. `rawCount` is how many entries
    // the answer had (also those that are not usable), to know whether another page may follow.
    std::vector<radionet_hit> parse_stations(const std::string& text, size_t& rawCount)
    {
        std::vector<radionet_hit> hits;
        rawCount = 0;

        const json data = json::parse(text, nullptr, false);
        if (data.is_discarded())
            return hits;

        const json* list = nullptr;
        json single;

        if (data.is_array())
        {
            list = &data;
        }
        else if (data.is_object())
        {
            for (const char* key : { "playables", "stations", "results" })
            {
                const auto it = data.find(key);
                if (it != data.end() && it->is_array())
                {
                    list = &*it;
                    break;
                }
            }

            if (list == nullptr && data.find("name") != data.end())
            {
                single = json::array({ data });
                list = &single;
            }
        }

        if (list == nullptr)
            return hits;

        for (const json& item : *list)
        {
            ++rawCount;

            radionet_hit hit;
            if (read_station(item, hit))
                hits.push_back(std::move(hit));
        }

        return hits;
    }

    // ---- requests ----------------------------------------------------------------------

    // Up to maxResults stations whose name or keywords match, a page at a time.
    bool search_stations(const std::string& query, size_t maxResults, abort_callback& abort,
        std::vector<radionet_hit>& hits, std::string& error)
    {
        hits.clear();
        error.clear();

        std::set<std::string> seen;

        for (size_t offset = 0; offset < maxResults; offset += kPageSize)
        {
            const std::string path = "/stations/search?query=" + percent_encode(query) +
                "&count=" + std::to_string(kPageSize) + "&offset=" + std::to_string(offset);

            std::string response;
            std::string pageError;

            if (!radionet_get(path, abort, response, pageError))
            {
                // A later page that fails keeps what the earlier ones found.
                if (offset == 0)
                    error = pageError;
                return offset != 0;
            }

            size_t rawCount = 0;
            std::vector<radionet_hit> page = parse_stations(response, rawCount);

            for (radionet_hit& hit : page)
            {
                if (seen.insert(hit.id).second)
                    hits.push_back(std::move(hit));
            }

            if (rawCount < kPageSize)
                break;
        }

        if (hits.size() > maxResults)
            hits.resize(maxResults);

        return true;
    }

    // What radio.net knows about one station (its stream address first of all).
    bool station_details(const std::string& id, abort_callback& abort, radionet_hit& hit,
        std::string& error)
    {
        std::string response;
        if (!radionet_get("/stations/details?stationIds=" + percent_encode(id), abort, response, error))
            return false;

        size_t rawCount = 0;
        std::vector<radionet_hit> found = parse_stations(response, rawCount);

        const radionet_hit* pick = nullptr;
        for (const radionet_hit& candidate : found)
        {
            if (pick == nullptr)
                pick = &candidate;
            if (candidate.id == id)
            {
                pick = &candidate;
                break;
            }
        }

        if (pick == nullptr)
        {
            error = "radio.net has no details for it";
            return false;
        }

        hit = *pick;
        return true;
    }

    class search_task : public threaded_process_callback
    {
    public:
        explicit search_task(std::string query) : m_query(std::move(query)) {}

        void run(threaded_process_status& status, abort_callback& abort) override
        {
            status.set_item("Searching radio.net...");
            search_stations(m_query, kTabMaxResults, abort, m_hits, m_error);
        }

        void on_done(HWND, bool) override {}

        std::vector<radionet_hit> take() { return std::move(m_hits); }
        const std::string& error() const { return m_error; }

    private:
        std::string m_query;
        std::vector<radionet_hit> m_hits;
        std::string m_error;
    };

    // Looks the stream address up for the stations that came without one.
    class resolve_task : public threaded_process_callback
    {
    public:
        explicit resolve_task(std::vector<json>& stations) : m_stations(stations) {}

        void run(threaded_process_status& status, abort_callback& abort) override
        {
            size_t wanted = 0;
            for (const json& station : m_stations)
                if (needs_lookup(station))
                    ++wanted;

            size_t done = 0;

            for (json& station : m_stations)
            {
                if (!needs_lookup(station))
                    continue;

                abort.check();
                status.set_progress(done++, wanted);
                status.set_item("Getting the stream address...");

                std::string error;
                radionet_hit detail;
                if (!station_details(text_of(station, "radionet_id"), abort, detail, error) ||
                    detail.url.empty())
                    continue;

                station["url"] = detail.url;
                if (!detail.codec.empty())
                    station["codec"] = detail.codec;
                if (detail.bitrate > 0)
                    station["bitrate"] = detail.bitrate;

                // What the search answer left out.
                const auto fill = [&](const char* key, const std::string& value)
                {
                    if (!value.empty() && text_of(station, key).empty())
                        station[key] = value;
                };

                fill("favicon", detail.logo);
                fill("description", detail.description);
                fill("tags", detail.genres);
                fill("country", detail.country);
                fill("language", detail.language);
            }
        }

        void on_done(HWND, bool) override {}

    private:
        static bool needs_lookup(const json& station)
        {
            return text_of(station, "url").empty() && !text_of(station, "radionet_id").empty();
        }

        std::vector<json>& m_stations;
    };

    // ---- the radio.net tab ---------------------------------------------------------------

    struct radionet_state
    {
        fb2k::CCoreDarkModeHooks darkHooks;
        std::vector<radionet_hit> hits;  // all the stations found
        std::vector<size_t> visible;     // table row -> index in hits (the filtered rows)
        std::string query;               // what the rows were searched for
        std::string filter;              // typed after the search: narrows the rows shown
        utag_sort_state sort;
    };

    void set_status(HWND dlg, const std::string& text)
    {
        SetDlgItemTextW(dlg, kIdRnStatus, wide(text).c_str());
    }

    std::string read_search(HWND dlg)
    {
        wchar_t buf[512] = {};
        GetDlgItemTextW(dlg, kIdRnSearch, buf, _countof(buf));

        try
        {
            return trim(wide_to_utf8(buf));
        }
        catch (...)
        {
            return {};
        }
    }

    int compare_hits(const radionet_hit& a, const radionet_hit& b, int column)
    {
        switch (column)
        {
        case 0: return compare_names(a.name, b.name);
        case 1: return compare_names(a.genres, b.genres);
        case 2: return compare_names(a.city, b.city);
        case 3: return compare_names(a.country, b.country);
        case 4: return compare_names(a.description, b.description);
        default: return 0;
        }
    }

    // Inline filter: the words typed (lower case, split at spaces) must all occur in the
    // station's name, genres, city, country or description.
    std::vector<std::string> filter_words(const std::string& filter)
    {
        std::vector<std::string> words;
        std::string current;

        for (const char c : lowercase_ascii(filter))
        {
            if (c == ' ' || c == '\t')
            {
                if (!current.empty())
                    words.push_back(std::move(current)), current.clear();
            }
            else
            {
                current += c;
            }
        }

        if (!current.empty())
            words.push_back(std::move(current));

        return words;
    }

    bool matches_filter(const radionet_hit& hit, const std::vector<std::string>& words)
    {
        if (words.empty())
            return true;

        const std::string haystack = lowercase_ascii(hit.name + " " + hit.genres + " " + hit.city +
            " " + hit.country + " " + hit.description);

        for (const std::string& word : words)
        {
            if (haystack.find(word) == std::string::npos)
                return false;
        }

        return true;
    }

    void render(HWND dlg, radionet_state& state)
    {
        const HWND list = GetDlgItem(dlg, kIdRnList);

        SendMessageW(list, WM_SETREDRAW, FALSE, 0);
        utag_listview_clear(list);
        state.visible.clear();

        const std::vector<std::string> words = filter_words(state.filter);

        for (size_t i = 0; i < state.hits.size(); ++i)
        {
            const radionet_hit& hit = state.hits[i];
            if (!matches_filter(hit, words))
                continue;

            state.visible.push_back(i);
            utag_listview_append(list, { wide(hit.name), wide(hit.genres), wide(hit.city),
                wide(hit.country), wide(hit.description) });
        }

        utag_listview_show_sort(list, state.sort);
        SendMessageW(list, WM_SETREDRAW, TRUE, 0);
        InvalidateRect(list, nullptr, TRUE);
    }

    void sort_hits(radionet_state& state)
    {
        utag_sort_rows(state.hits, state.sort,
            [](const radionet_hit&) { return true; }, compare_hits);
    }

    // Header click: sort by that column (again: reverse). The selection is kept.
    void sort_by_column(HWND dlg, radionet_state& state, int column)
    {
        const HWND list = GetDlgItem(dlg, kIdRnList);

        if (column < 0 || column > 4 || state.hits.empty()) // Station .. Description
            return;

        // The selection is remembered by station (a row is a place in the filtered view).
        std::vector<char> wasSelected(state.hits.size(), 0);
        for (const int row : utag_listview_selected(list))
        {
            if (row >= 0 && static_cast<size_t>(row) < state.visible.size())
                wasSelected[state.visible[static_cast<size_t>(row)]] = 1;
        }

        utag_sort_click(state.sort, column);
        const std::vector<size_t> order = utag_sort_rows(state.hits, state.sort,
            [](const radionet_hit&) { return true; }, compare_hits);

        render(dlg, state);

        std::vector<int> rows;
        for (size_t n = 0; n < state.visible.size(); ++n)
        {
            if (wasSelected[order[state.visible[n]]])
                rows.push_back(static_cast<int>(n));
        }

        utag_listview_select(list, rows);
    }

    void run_search(HWND dlg, radionet_state& state)
    {
        const std::string text = read_search(dlg);

        if (text.empty())
        {
            set_status(dlg, "Type a station name or keyword, then press Enter.");
            return;
        }

        service_ptr_t<search_task> task = new service_impl_t<search_task>(text);

        if (!utag_run_modal(task,
            threaded_process::flag_show_abort | threaded_process::flag_show_delayed,
            dlg, "Searching radio.net..."))
        {
            set_status(dlg, "Cancelled.");
            return;
        }

        if (!task->error().empty())
        {
            set_status(dlg, "radio.net: " + task->error() + ".");
            return;
        }

        state.hits = task->take();
        state.query = text;
        state.filter.clear();

        if (state.sort.column < 0)
            state.sort.column = 0; // by station name until a header is clicked

        sort_hits(state);
        render(dlg, state);

        std::string status = std::to_string(state.hits.size()) + " stations. Type to filter them.";
        if (state.hits.size() >= kTabMaxResults)
            status = "The first " + std::to_string(kTabMaxResults) +
                " stations. Type to filter them, or search for something more specific.";

        set_status(dlg, status);

        if (!state.hits.empty())
            SetFocus(GetDlgItem(dlg, kIdRnList));
    }

    // Typing in the search box (other than the text the rows were searched for) narrows the
    // rows shown; Enter still searches radio.net. The stations are in memory, so it is instant.
    void apply_filter(HWND dlg, radionet_state& state)
    {
        if (state.hits.empty())
            return;

        const std::string text = read_search(dlg);
        const std::string filter = (text == state.query) ? std::string() : text;

        if (filter == state.filter)
            return;

        state.filter = filter;
        render(dlg, state);

        if (filter.empty())
            set_status(dlg, std::to_string(state.hits.size()) + " stations. Type to filter them.");
        else
            set_status(dlg, std::to_string(state.visible.size()) + " of " +
                std::to_string(state.hits.size()) + " stations match. Press Enter to search radio.net for it.");
    }

    void import_selected(HWND dlg, radionet_state& state)
    {
        std::vector<json> stations;

        for (const int row : utag_listview_selected(GetDlgItem(dlg, kIdRnList)))
        {
            if (row >= 0 && static_cast<size_t>(row) < state.visible.size())
                stations.push_back(state.hits[state.visible[static_cast<size_t>(row)]].station);
        }

        if (stations.empty())
        {
            set_status(dlg, "Select one or more stations first.");
            return;
        }

        std::wstring folder;
        if (!get_default_folder(folder, false))
            return;

        std::string note;
        if (!radionet_resolve_stations(dlg, stations, note))
        {
            set_status(dlg, "Cancelled.");
            return;
        }

        if (stations.empty())
        {
            set_status(dlg, note.empty() ? std::string("No stream address was found.") : note);
            return;
        }

        const size_t count = stations.size();

        radio_start_import_stations("radio.net", "radio.net - " + state.query,
            std::move(stations), folder, true);

        set_status(dlg, "Importing " + std::to_string(count) + " station(s)..." +
            (note.empty() ? std::string() : " " + note));
    }

    INT_PTR CALLBACK radionet_proc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
    {
        auto* state = reinterpret_cast<radionet_state*>(GetWindowLongPtrW(dlg, DWLP_USER));

        switch (msg)
        {
        case WM_INITDIALOG:
        {
            state = reinterpret_cast<radionet_state*>(lp);
            SetWindowLongPtrW(dlg, DWLP_USER, lp);

            state->darkHooks.AddDialogWithControls(dlg);

            {
                static const utag_lv_column columns[] = {
                    { L"Station", 170, false }, { L"Genres", 100, false }, { L"City", 85, false },
                    { L"Country", 80, false }, { L"Description", 70, false }
                };
                utag_listview_create(dlg, kIdRnList, 8, 24, 504, 166, columns, _countof(columns),
                    utag_pane_columns_load(dlg, utag_pane_columns::radio_net));
            }

            SendDlgItemMessageW(dlg, kIdRnSearch, EM_SETCUEBANNER, TRUE,
                reinterpret_cast<LPARAM>(L"Station name or keyword, then press Enter; typing filters the list"));

            set_status(dlg, "Search radio.net by station name or keyword.");

            SetFocus(GetDlgItem(dlg, kIdRnSearch));
            return FALSE;
        }

        case WM_COMMAND:
        {
            if (state == nullptr)
                break;

            const int id = LOWORD(wp);
            const int code = HIWORD(wp);

            if (id == kIdRnSearch)
            {
                // Typing filters the rows shown; the search itself runs on Enter.
                if (code == EN_CHANGE)
                    apply_filter(dlg, *state);
                return TRUE;
            }

            if (id == IDCANCEL)
            {
                if (GetFocus() == GetDlgItem(dlg, kIdRnSearch) && !read_search(dlg).empty())
                {
                    SetDlgItemTextW(dlg, kIdRnSearch, L""); // Esc clears the box first
                    return TRUE;
                }

                utag_search_window_close(dlg);
                return TRUE;
            }

            if (id == IDOK)
            {
                // Enter in the list imports the selection; anywhere else it searches.
                if (GetFocus() == GetDlgItem(dlg, kIdRnList))
                    import_selected(dlg, *state);
                else
                    run_search(dlg, *state);
                return TRUE;
            }

            if (id == kIdRnSearchButton)
            {
                run_search(dlg, *state);
                return TRUE;
            }

            if (id == kIdRnImport)
            {
                import_selected(dlg, *state);
                return TRUE;
            }

            break;
        }

        case WM_NOTIFY:
        {
            const NMHDR* notification = reinterpret_cast<const NMHDR*>(lp);
            if (notification == nullptr || state == nullptr || notification->idFrom != kIdRnList)
                break;

            if (notification->code == NM_DBLCLK)
            {
                import_selected(dlg, *state);
                return TRUE;
            }

            if (notification->code == LVN_COLUMNCLICK)
            {
                sort_by_column(dlg, *state, reinterpret_cast<const NMLISTVIEW*>(lp)->iSubItem);
                return TRUE;
            }
            break;
        }

        case WM_DESTROY:
        {
            // The column widths are remembered (window and panel each have their own).
            const std::string widths = utag_listview_widths_text(GetDlgItem(dlg, kIdRnList));
            if (!widths.empty())
                utag_pane_columns_save(dlg, utag_pane_columns::radio_net, widths.c_str());
            break;
        }

        case WM_NCDESTROY:
            SetWindowLongPtrW(dlg, DWLP_USER, 0);
            delete state;
            break;
        }

        return FALSE;
    }

    HWND create_radionet_pane(HWND parent)
    {
        constexpr WORD kButton = 0x0080, kEdit = 0x0081, kStatic = 0x0082;

        dialog_template t;
        t.begin(WS_CHILD | DS_CONTROL,
            0, 0, kUtagPaneWidth, kUtagPaneHeight, L"", L"Segoe UI", 8);

        t.item(kEdit, ES_AUTOHSCROLL | WS_BORDER | WS_TABSTOP, 8, 7, 504, 13, kIdRnSearch, L"");
        t.item(kStatic, SS_LEFT, 8, 194, 504, 10, kIdRnStatus, L"");
        t.item(kButton, BS_PUSHBUTTON | WS_TABSTOP, 8, 212, 60, 14, kIdRnSearchButton, L"Search");
        t.item(kButton, BS_PUSHBUTTON | WS_TABSTOP, 72, 212, 80, 14, kIdRnImport, L"Import selected");

        auto* state = new radionet_state;
        const HWND dlg = CreateDialogIndirectParamW(core_api::get_my_instance(), t.data(),
            parent, radionet_proc, reinterpret_cast<LPARAM>(state));

        if (dlg == nullptr)
        {
            delete state;
            return nullptr;
        }

        return dlg;
    }
}

HWND utag_create_radionet_pane(HWND parent)
{
    return create_radionet_pane(parent);
}

bool radionet_search_by_name(const std::string& query, size_t maxResults, abort_callback& abort,
    std::vector<radionet_hit>& hits, std::string& error)
{
    return search_stations(query, maxResults, abort, hits, error);
}

bool radionet_resolve_stations(HWND owner, std::vector<json>& stations, std::string& note)
{
    note.clear();

    bool lookup = false;
    for (const json& station : stations)
    {
        if (text_of(station, "url").empty() && !text_of(station, "radionet_id").empty())
        {
            lookup = true;
            break;
        }
    }

    if (lookup)
    {
        service_ptr_t<resolve_task> task = new service_impl_t<resolve_task>(stations);

        if (!utag_run_modal(task,
            threaded_process::flag_show_abort | threaded_process::flag_show_progress |
            threaded_process::flag_show_delayed,
            owner, "Getting the radio.net stream addresses..."))
            return false;
    }

    // A station that still has no stream address cannot be played: left out.
    const size_t before = stations.size();

    stations.erase(std::remove_if(stations.begin(), stations.end(),
        [](const json& station) { return !is_http(text_of(station, "url")); }), stations.end());

    const size_t skipped = before - stations.size();
    if (skipped > 0)
        note = std::to_string(skipped) + " station(s) without a stream address were skipped.";

    return true;
}

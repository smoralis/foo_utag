#include "utag_radio.h"
#include "utag_theme.h"
#include "utag_listview.h"

#include <algorithm>
#include <string>
#include <thread>
#include <vector>

#include <winhttp.h>

#pragma comment(lib, "winhttp.lib")

// -----------------------------------------------------------------------------
// Live365
//
// Live365's public API (https://api.live365.com/v2):
//
//   GET  /v2/genres   the genre tree: [{ name, playing-stations-count,
//                     sub-genres: [{ id, name, playing-stations-count }] }]
//   POST /v2/search   body {"title": "<name>"} or {"genres": [<sub-genre id>]};
//                     answers a list (or { stations: [...] }) of stations:
//                     { station-name, stream_urls: [{ url }] | stream-url,
//                       listening-urls: [{ url, encoding, bitrate }], slug,
//                       mount-id, logo, description, genres: [{ name }] }
//                     The first of listening-urls is the stream address, so its
//                     encoding and bitrate are the station's format. A station's page
//                     is https://live365.com/station/<slug>-<mount-id>.
//
// This file has the HTTPS requests (WinHTTP: the SDK's HTTP client has no JSON POST),
// the Live365 tab of the Search window, and the name search that the All tab uses.
// Stations are imported through the same code as Radio Browser: a Radio Browser
// shaped station object (name, url, tags, favicon) plus the Live365 details.
// -----------------------------------------------------------------------------

namespace
{
    constexpr int kIdLvTitle = 1801;
    constexpr int kIdLvSearch = 1802;
    constexpr int kIdLvGenre = 1803;
    constexpr int kIdLvList = 1804;
    constexpr int kIdLvStatus = 1805;
    constexpr int kIdLvSearchButton = 1806;
    constexpr int kIdLvImport = 1807;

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

    // One HTTPS request to api.live365.com. `body` (JSON) makes it a POST with that
    // body. Blocks until the answer is in; the timeouts keep it from hanging.
    bool live365_request(const wchar_t* method, const wchar_t* path, const std::string* body,
        abort_callback& abort, std::string& response, std::string& error)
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

        winhttp_handle connection(WinHttpConnect(session.handle, L"api.live365.com",
            INTERNET_DEFAULT_HTTPS_PORT, 0));
        if (!connection.valid())
        {
            error = windows_error_text("could not connect to Live365");
            return false;
        }

        winhttp_handle request(WinHttpOpenRequest(connection.handle, method, path, nullptr,
            WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE));
        if (!request.valid())
        {
            error = windows_error_text("could not open the request");
            return false;
        }

        std::wstring headers = L"Accept: application/json\r\n";
        if (body != nullptr)
            headers += L"Content-Type: application/json; charset=UTF-8\r\n";

        abort.check();

        const DWORD length = body != nullptr ? static_cast<DWORD>(body->size()) : 0;

        if (!WinHttpSendRequest(request.handle, headers.c_str(), static_cast<DWORD>(-1),
            body != nullptr ? const_cast<char*>(body->data()) : WINHTTP_NO_REQUEST_DATA,
            length, length, 0))
        {
            error = windows_error_text("Live365 did not answer");
            return false;
        }

        if (!WinHttpReceiveResponse(request.handle, nullptr))
        {
            error = windows_error_text("Live365 did not answer");
            return false;
        }

        DWORD status = 0;
        DWORD statusSize = sizeof(status);
        if (WinHttpQueryHeaders(request.handle,
            WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
            WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusSize, WINHTTP_NO_HEADER_INDEX) &&
            status != 200)
        {
            error = "Live365 answered HTTP " + std::to_string(status);
            return false;
        }

        for (;;)
        {
            abort.check();

            DWORD available = 0;
            if (!WinHttpQueryDataAvailable(request.handle, &available))
            {
                error = windows_error_text("the Live365 answer was interrupted");
                return false;
            }

            if (available == 0)
                break;

            std::string chunk(available, '\0');
            DWORD read = 0;
            if (!WinHttpReadData(request.handle, chunk.data(), available, &read))
            {
                error = windows_error_text("the Live365 answer was interrupted");
                return false;
            }

            response.append(chunk.data(), read);

            if (response.size() > 64u * 1024u * 1024u)
            {
                error = "the Live365 answer is too large";
                return false;
            }
        }

        return true;
    }

    std::string text_of(const json& object, const char* key)
    {
        const auto it = object.find(key);
        if (it == object.end() || !it->is_string())
            return {};
        return it->get<std::string>();
    }

    std::string trim(const std::string& text)
    {
        const char* space = " \t\r\n";
        const size_t first = text.find_first_not_of(space);
        if (first == std::string::npos)
            return {};
        return text.substr(first, text.find_last_not_of(space) - first + 1);
    }

    // ---- stations ---------------------------------------------------------------------

    // The stations of a /v2/search answer. The answer is a list, or an object with a
    // "stations" list. A station without a stream address cannot be played: left out.
    std::vector<live365_hit> parse_stations(const std::string& text)
    {
        std::vector<live365_hit> hits;

        const json data = json::parse(text, nullptr, false);
        if (data.is_discarded())
            return hits;

        const json* list = nullptr;
        if (data.is_array())
            list = &data;
        else if (data.is_object())
        {
            const auto it = data.find("stations");
            if (it != data.end() && it->is_array())
                list = &*it;
        }

        if (list == nullptr)
            return hits;

        for (const json& item : *list)
        {
            if (!item.is_object())
                continue;

            live365_hit hit;

            hit.name = trim(text_of(item, "station-name"));

            const auto urls = item.find("stream_urls");
            if (urls != item.end() && urls->is_array() && !urls->empty() && (*urls)[0].is_object())
                hit.url = trim(text_of((*urls)[0], "url"));
            if (hit.url.empty())
                hit.url = trim(text_of(item, "stream-url"));

            if (hit.name.empty() || hit.url.empty())
                continue;

            const auto mount = item.find("mount-id");
            if (mount != item.end())
            {
                if (mount->is_string())
                    hit.mountId = mount->get<std::string>();
                else if (mount->is_number_integer())
                    hit.mountId = std::to_string(mount->get<long long>());
            }

            hit.logo = trim(text_of(item, "logo"));
            hit.description = trim(text_of(item, "description"));

            // Format and bitrate come from "listening-urls" ({ url, encoding, bitrate }):
            // the entry that is the stream address, else the first one.
            const auto listening = item.find("listening-urls");
            if (listening != item.end() && listening->is_array())
            {
                const json* pick = nullptr;
                for (const json& entry : *listening)
                {
                    if (!entry.is_object())
                        continue;
                    if (pick == nullptr)
                        pick = &entry;
                    if (trim(text_of(entry, "url")) == hit.url)
                    {
                        pick = &entry;
                        break;
                    }
                }

                if (pick != nullptr)
                {
                    hit.codec = trim(text_of(*pick, "encoding"));
                    for (char& c : hit.codec)
                        if (c >= 'a' && c <= 'z')
                            c = static_cast<char>(c - 'a' + 'A');

                    const auto rate = pick->find("bitrate");
                    if (rate != pick->end())
                    {
                        if (rate->is_number() && rate->get<double>() > 0)
                            hit.bitrate = static_cast<int>(rate->get<double>());
                        else if (rate->is_string())
                            hit.bitrate = (std::max)(0, atoi(rate->get<std::string>().c_str()));
                    }
                }
            }

            // The station's page: live365.com/station/<slug>-<mount id>.
            const std::string slug = trim(text_of(item, "slug"));
            if (!slug.empty() && !hit.mountId.empty())
                hit.homepage = "https://live365.com/station/" + slug + "-" + hit.mountId;

            const auto genres = item.find("genres");
            if (genres != item.end() && genres->is_array())
            {
                for (const json& genre : *genres)
                {
                    const std::string name = genre.is_object() ? trim(text_of(genre, "name")) : std::string();
                    if (name.empty())
                        continue;

                    if (!hit.genres.empty())
                        hit.genres += ", ";
                    hit.genres += name;
                }
            }

            // The Radio Browser shaped station the importer turns into a .utag file.
            json station = json::object();
            station["name"] = hit.name;
            station["url"] = hit.url;
            station["source"] = "Live365";
            if (!hit.genres.empty())
                station["tags"] = hit.genres; // comma separated: becomes the genre
            if (!hit.logo.empty())
                station["favicon"] = hit.logo;
            if (!hit.description.empty())
                station["description"] = hit.description;
            if (!hit.mountId.empty())
                station["mount_id"] = hit.mountId;
            if (!hit.codec.empty())
                station["codec"] = hit.codec;
            if (hit.bitrate > 0)
                station["bitrate"] = hit.bitrate;
            if (!hit.homepage.empty())
                station["homepage"] = hit.homepage;

            hit.station = std::move(station);
            hits.push_back(std::move(hit));
        }

        return hits;
    }

    bool search_request(const json& body, abort_callback& abort,
        std::vector<live365_hit>& hits, std::string& error)
    {
        std::string response;
        const std::string payload = body.dump();

        if (!live365_request(L"POST", L"/v2/search", &payload, abort, response, error))
            return false;

        hits = parse_stations(response);
        return true;
    }

    // ---- genres -----------------------------------------------------------------------

    struct live365_genre
    {
        json id;            // as Live365 gives it (sent back unchanged)
        std::string label;  // "Rock > Classic Rock"
        std::string name;   // "Classic Rock"
    };

    std::vector<live365_genre> parse_genres(const std::string& text)
    {
        std::vector<live365_genre> genres;

        const json data = json::parse(text, nullptr, false);
        if (data.is_discarded() || !data.is_array())
            return genres;

        for (const json& group : data)
        {
            if (!group.is_object())
                continue;

            const std::string parent = trim(text_of(group, "name"));

            const auto subs = group.find("sub-genres");
            if (subs == group.end() || !subs->is_array())
                continue;

            for (const json& sub : *subs)
            {
                if (!sub.is_object() || sub.find("id") == sub.end())
                    continue;

                live365_genre genre;
                genre.id = sub["id"];
                genre.name = trim(text_of(sub, "name"));
                genre.label = parent.empty() ? genre.name : parent + " > " + genre.name;

                if (!genre.name.empty())
                    genres.push_back(std::move(genre));
            }
        }

        // A-Z by the label shown in the box ("Rock > Classic Rock"), ignoring case and
        // in the user's language (so accented letters sort with their base letter).
        std::stable_sort(genres.begin(), genres.end(),
            [](const live365_genre& a, const live365_genre& b)
            {
                try
                {
                    return CompareStringW(LOCALE_USER_DEFAULT, NORM_IGNORECASE,
                        utf8_to_wide(a.label).c_str(), -1,
                        utf8_to_wide(b.label).c_str(), -1) == CSTR_LESS_THAN;
                }
                catch (...)
                {
                    return a.label < b.label;
                }
            });

        return genres;
    }

    // ---- background tasks (modal, with an abort button) --------------------------------

    // The genre list is loaded once per session, on a worker thread: no progress window,
    // and nothing waits for it (the tab may be created while foobar2000 is starting).
    // Panes that are waiting for it get WM_LV_GENRES_READY.
    constexpr UINT WM_LV_GENRES_READY = WM_APP + 0x1C4;

    // Main thread only, except the worker thread itself.
    struct genre_loader
    {
        bool loaded = false;
        bool loading = false;
        std::string error;                 // last failure ("" = none)
        std::vector<live365_genre> genres;
        std::vector<HWND> waiters;
        abort_callback_impl abort;
        std::thread thread;
    };
    genre_loader g_genreLoader;

    class genres_done : public main_thread_callback
    {
    public:
        genres_done(std::vector<live365_genre> genres, std::string error)
            : m_genres(std::move(genres)), m_error(std::move(error)) {}

        void callback_run() override
        {
            g_genreLoader.loading = false;
            g_genreLoader.error = m_error;
            if (!m_genres.empty())
            {
                g_genreLoader.genres = std::move(m_genres);
                g_genreLoader.loaded = true;
            }

            std::vector<HWND> waiters;
            waiters.swap(g_genreLoader.waiters);
            for (HWND h : waiters)
                if (IsWindow(h)) PostMessageW(h, WM_LV_GENRES_READY, 0, 0);
        }

    private:
        std::vector<live365_genre> m_genres;
        std::string m_error;
    };

    // Starts the download unless one is running; `notify` is told when it ends.
    void start_genre_load(HWND notify)
    {
        if (notify != nullptr && std::find(g_genreLoader.waiters.begin(),
            g_genreLoader.waiters.end(), notify) == g_genreLoader.waiters.end())
            g_genreLoader.waiters.push_back(notify);

        if (g_genreLoader.loading)
            return;
        g_genreLoader.loading = true;

        if (g_genreLoader.thread.joinable())
            g_genreLoader.thread.join(); // the previous run has already finished

        g_genreLoader.thread = std::thread([]
            {
                std::vector<live365_genre> genres;
                std::string error;
                try
                {
                    std::string response;
                    if (live365_request(L"GET", L"/v2/genres", nullptr,
                        g_genreLoader.abort, response, error))
                    {
                        genres = parse_genres(response);
                        if (genres.empty())
                            error = "Live365 sent no genres";
                    }
                }
                catch (const exception_aborted&) { return; } // shutting down
                catch (const std::exception& e) { error = e.what(); }
                catch (...) { error = "Could not load the Live365 genres."; }

                if (g_genreLoader.abort.is_set())
                    return;

                main_thread_callback::ptr done =
                    new service_impl_t<genres_done>(std::move(genres), std::move(error));
                main_thread_callback_add(done);
            });
    }

    // Stops the download and waits for the thread, so nothing runs in this DLL after it
    // is unloaded.
    class live365_initquit : public initquit
    {
    public:
        void on_quit() override
        {
            g_genreLoader.abort.set();
            if (g_genreLoader.thread.joinable())
                g_genreLoader.thread.join();
        }
    };

    initquit_factory_t<live365_initquit> g_live365_initquit;

    class search_task : public threaded_process_callback
    {
    public:
        explicit search_task(json body) : m_body(std::move(body)) {}

        void run(threaded_process_status& status, abort_callback& abort) override
        {
            status.set_item("Searching Live365...");
            search_request(m_body, abort, m_hits, m_error);
        }

        void on_done(HWND, bool) override {}

        std::vector<live365_hit> take() { return std::move(m_hits); }
        const std::string& error() const { return m_error; }

    private:
        json m_body;
        std::vector<live365_hit> m_hits;
        std::string m_error;
    };

    // ---- the Live365 tab ---------------------------------------------------------------

    struct live365_state
    {
        fb2k::CCoreDarkModeHooks darkHooks;
        std::vector<live365_genre> genres; // combo item i + 1 is genres[i]
        std::vector<live365_hit> hits;     // all the stations found
        std::vector<size_t> visible;       // table row -> index in hits (the filtered rows)
        std::string query;                 // what the rows were searched for
        std::string searched;              // the search box's text at that search
        std::string filter;                // typed after the search: narrows the rows shown
        utag_sort_state sort;
    };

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

    void set_status(HWND dlg, const std::string& text)
    {
        SetDlgItemTextW(dlg, kIdLvStatus, wide(text).c_str());
    }

    std::string read_search(HWND dlg)
    {
        wchar_t buf[512] = {};
        GetDlgItemTextW(dlg, kIdLvSearch, buf, _countof(buf));

        try
        {
            return trim(wide_to_utf8(buf));
        }
        catch (...)
        {
            return {};
        }
    }

    int compare_hits(const live365_hit& a, const live365_hit& b, int column)
    {
        switch (column)
        {
        case 0: return compare_names(a.name, b.name);
        case 1: return compare_names(a.genres, b.genres);
        case 2: return compare_names(a.codec, b.codec);
        case 3: return (a.bitrate > b.bitrate) - (a.bitrate < b.bitrate);
        case 4: return compare_names(a.description, b.description);
        default: return 0;
        }
    }

    // Inline filter: the words typed (lower case, split at spaces) must all occur in the
    // station's name, genres, format, bitrate or description.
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

    bool matches_filter(const live365_hit& hit, const std::vector<std::string>& words)
    {
        if (words.empty())
            return true;

        const std::string haystack = lowercase_ascii(hit.name + " " + hit.genres + " " +
            hit.codec + " " + (hit.bitrate > 0 ? std::to_string(hit.bitrate) : std::string()) +
            " " + hit.description);

        for (const std::string& word : words)
        {
            if (haystack.find(word) == std::string::npos)
                return false;
        }

        return true;
    }

    void render(HWND dlg, live365_state& state)
    {
        const HWND list = GetDlgItem(dlg, kIdLvList);

        SendMessageW(list, WM_SETREDRAW, FALSE, 0);
        utag_listview_clear(list);
        state.visible.clear();

        const std::vector<std::string> words = filter_words(state.filter);

        for (size_t i = 0; i < state.hits.size(); ++i)
        {
            const live365_hit& hit = state.hits[i];
            if (!matches_filter(hit, words))
                continue;

            state.visible.push_back(i);
            utag_listview_append(list, { wide(hit.name), wide(hit.genres), wide(hit.codec),
                hit.bitrate > 0 ? std::to_wstring(hit.bitrate) : std::wstring(),
                wide(hit.description) });
        }

        utag_listview_show_sort(list, state.sort);
        SendMessageW(list, WM_SETREDRAW, TRUE, 0);
        InvalidateRect(list, nullptr, TRUE);
    }

    void sort_hits(live365_state& state)
    {
        utag_sort_rows(state.hits, state.sort,
            [](const live365_hit&) { return true; }, compare_hits);
    }

    // Header click: sort by that column (again: reverse). The selection is kept.
    void sort_by_column(HWND dlg, live365_state& state, int column)
    {
        const HWND list = GetDlgItem(dlg, kIdLvList);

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
            [](const live365_hit&) { return true; }, compare_hits);

        render(dlg, state);

        std::vector<int> rows;
        for (size_t n = 0; n < state.visible.size(); ++n)
        {
            if (wasSelected[order[state.visible[n]]])
                rows.push_back(static_cast<int>(n));
        }

        utag_listview_select(list, rows);
    }

    void fill_genres(HWND dlg, live365_state& state)
    {
        const HWND combo = GetDlgItem(dlg, kIdLvGenre);

        SendMessageW(combo, CB_RESETCONTENT, 0, 0);
        SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"All genres"));

        for (const live365_genre& genre : state.genres)
            SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(wide(genre.label).c_str()));

        SendMessageW(combo, CB_SETCURSEL, 0, 0);
    }

    void run_search(HWND dlg, live365_state& state)
    {
        const std::string text = read_search(dlg);
        const LRESULT selected = SendDlgItemMessageW(dlg, kIdLvGenre, CB_GETCURSEL, 0, 0);

        const live365_genre* genre = nullptr;
        if (selected > 0 && static_cast<size_t>(selected) <= state.genres.size())
            genre = &state.genres[static_cast<size_t>(selected) - 1];

        if (text.empty() && genre == nullptr)
        {
            set_status(dlg, "Type a station name, or choose a genre.");
            return;
        }

        // By name when there is a name (a genre then narrows the answer); else by genre.
        json body = json::object();
        if (!text.empty())
            body["title"] = text;
        else
            body["genres"] = json::array({ genre->id });

        service_ptr_t<search_task> task = new service_impl_t<search_task>(body);

        if (!utag_run_modal(task,
            threaded_process::flag_show_abort | threaded_process::flag_show_delayed,
            dlg, "Searching Live365..."))
        {
            set_status(dlg, "Cancelled.");
            return;
        }

        if (!task->error().empty())
        {
            set_status(dlg, "Live365: " + task->error() + ".");
            return;
        }

        std::vector<live365_hit> hits = task->take();

        if (!text.empty() && genre != nullptr)
        {
            const std::string wanted = lowercase_ascii(genre->name);
            hits.erase(std::remove_if(hits.begin(), hits.end(),
                [&](const live365_hit& hit)
                {
                    return lowercase_ascii(hit.genres).find(wanted) == std::string::npos;
                }), hits.end());
        }

        state.hits = std::move(hits);
        state.query = text.empty() ? (genre != nullptr ? genre->name : std::string()) : text;
        state.searched = text; // what is typed from now on (differently) filters the rows
        state.filter.clear();

        if (state.sort.column < 0)
            state.sort.column = 0; // by station name until a header is clicked

        sort_hits(state);
        render(dlg, state);

        set_status(dlg, std::to_string(state.hits.size()) + " stations. Type to filter them.");

        if (!state.hits.empty())
            SetFocus(GetDlgItem(dlg, kIdLvList));
    }

    // Typing in the search box (other than the text the rows were searched for) narrows the
    // rows shown; Enter still searches Live365. The stations are in memory, so it is instant.
    void apply_filter(HWND dlg, live365_state& state)
    {
        if (state.hits.empty())
            return;

        const std::string text = read_search(dlg);
        const std::string filter = (text == state.searched) ? std::string() : text;

        if (filter == state.filter)
            return;

        state.filter = filter;
        render(dlg, state);

        if (filter.empty())
            set_status(dlg, std::to_string(state.hits.size()) + " stations. Type to filter them.");
        else
            set_status(dlg, std::to_string(state.visible.size()) + " of " +
                std::to_string(state.hits.size()) + " stations match. Press Enter to search Live365 for it.");
    }

    void import_selected(HWND dlg, live365_state& state)
    {
        std::vector<json> stations;

        for (const int row : utag_listview_selected(GetDlgItem(dlg, kIdLvList)))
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

        const size_t count = stations.size();

        radio_start_import_stations("Live365", "Live365 - " + state.query,
            std::move(stations), folder, true);

        set_status(dlg, "Importing " + std::to_string(count) + " station(s)...");
    }

    INT_PTR CALLBACK live365_proc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
    {
        auto* state = reinterpret_cast<live365_state*>(GetWindowLongPtrW(dlg, DWLP_USER));

        switch (msg)
        {
        case WM_INITDIALOG:
        {
            state = reinterpret_cast<live365_state*>(lp);
            SetWindowLongPtrW(dlg, DWLP_USER, lp);

            state->darkHooks.AddDialogWithControls(dlg);

            {
                static const utag_lv_column columns[] = {
                    { L"Station", 170, false }, { L"Genres", 100, false }, { L"Format", 40, false },
                    { L"Bitrate", 45, true }, { L"Description", 145, false }
                };
                utag_listview_create(dlg, kIdLvList, 8, 37, 504, 153, columns, _countof(columns),
                    utag_pane_columns_load(dlg, utag_pane_columns::live365));
            }

            SendDlgItemMessageW(dlg, kIdLvSearch, EM_SETCUEBANNER, TRUE,
                reinterpret_cast<LPARAM>(L"Station name, then press Enter (or choose a genre); typing filters the list"));

            fill_genres(dlg, *state);

            // The genre list comes from Live365: loaded once per session, in the
            // background (no window); the box is filled when it arrives.
            if (g_genreLoader.loaded)
            {
                state->genres = g_genreLoader.genres;
                fill_genres(dlg, *state);
                set_status(dlg, "Search Live365 by station name, or choose a genre.");
            }
            else
            {
                set_status(dlg, "Loading the Live365 genres in the background... "
                    "Searching by name already works.");
                start_genre_load(dlg);
            }

            SetFocus(GetDlgItem(dlg, kIdLvSearch));
            return FALSE;
        }

        case WM_COMMAND:
        {
            if (state == nullptr)
                break;

            const int id = LOWORD(wp);
            const int code = HIWORD(wp);

            if (id == kIdLvSearch)
            {
                // Typing filters the rows shown; the search itself runs on Enter.
                if (code == EN_CHANGE)
                    apply_filter(dlg, *state);
                return TRUE;
            }

            if (id == kIdLvGenre)
            {
                // Choosing a genre (with no name typed) searches at once.
                if (code == CBN_SELCHANGE && read_search(dlg).empty())
                    run_search(dlg, *state);
                return TRUE;
            }

            if (id == IDCANCEL)
            {
                if (GetFocus() == GetDlgItem(dlg, kIdLvSearch) && !read_search(dlg).empty())
                {
                    SetDlgItemTextW(dlg, kIdLvSearch, L""); // Esc clears the box first
                    return TRUE;
                }

                utag_search_window_close(dlg);
                return TRUE;
            }

            if (id == IDOK)
            {
                // Enter in the list imports the selection; anywhere else it searches.
                if (GetFocus() == GetDlgItem(dlg, kIdLvList))
                    import_selected(dlg, *state);
                else
                    run_search(dlg, *state);
                return TRUE;
            }

            if (id == kIdLvSearchButton)
            {
                run_search(dlg, *state);
                return TRUE;
            }

            if (id == kIdLvImport)
            {
                import_selected(dlg, *state);
                return TRUE;
            }

            break;
        }

        case WM_NOTIFY:
        {
            const NMHDR* notification = reinterpret_cast<const NMHDR*>(lp);
            if (notification == nullptr || state == nullptr || notification->idFrom != kIdLvList)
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

        case WM_LV_GENRES_READY:
            if (state != nullptr)
            {
                if (g_genreLoader.loaded)
                {
                    state->genres = g_genreLoader.genres;
                    fill_genres(dlg, *state);
                    set_status(dlg, "Search Live365 by station name, or choose a genre.");
                }
                else
                {
                    set_status(dlg, "Live365 genres: " +
                        (g_genreLoader.error.empty() ? std::string("unknown error") : g_genreLoader.error) +
                        ". Searching by name still works.");
                }
            }
            return TRUE;

        case WM_DESTROY:
        {
            // The column widths are remembered (window and panel each have their own).
            const std::string widths = utag_listview_widths_text(GetDlgItem(dlg, kIdLvList));
            if (!widths.empty())
                utag_pane_columns_save(dlg, utag_pane_columns::live365, widths.c_str());
            break;
        }

        case WM_NCDESTROY:
            g_genreLoader.waiters.erase(
                std::remove(g_genreLoader.waiters.begin(), g_genreLoader.waiters.end(), dlg),
                g_genreLoader.waiters.end());
            SetWindowLongPtrW(dlg, DWLP_USER, 0);
            delete state;
            break;
        }

        return FALSE;
    }

    HWND create_live365_pane(HWND parent)
    {
        constexpr WORD kButton = 0x0080, kEdit = 0x0081, kStatic = 0x0082, kComboBox = 0x0085;

        dialog_template t;
        t.begin(WS_CHILD | DS_CONTROL,
            0, 0, kUtagPaneWidth, kUtagPaneHeight, L"", L"Segoe UI", 8);

        t.item(kStatic, SS_LEFT, 8, 6, 504, 10, kIdLvTitle, L"Live365 Internet Radio Directory");
        t.item(kEdit, ES_AUTOHSCROLL | WS_BORDER | WS_TABSTOP, 8, 20, 330, 13, kIdLvSearch, L"");
        t.item(kComboBox, CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, 344, 20, 168, 120, kIdLvGenre, L"");
        t.item(kStatic, SS_LEFT, 8, 194, 504, 10, kIdLvStatus, L"");
        t.item(kButton, BS_PUSHBUTTON | WS_TABSTOP, 8, 212, 60, 14, kIdLvSearchButton, L"Search");
        t.item(kButton, BS_PUSHBUTTON | WS_TABSTOP, 72, 212, 80, 14, kIdLvImport, L"Import selected");

        auto* state = new live365_state;
        const HWND dlg = CreateDialogIndirectParamW(core_api::get_my_instance(), t.data(),
            parent, live365_proc, reinterpret_cast<LPARAM>(state));

        if (dlg == nullptr)
        {
            delete state;
            return nullptr;
        }

        return dlg;
    }
}

HWND utag_create_live365_pane(HWND parent)
{
    return create_live365_pane(parent);
}

bool live365_search_by_name(const std::string& query, abort_callback& abort,
    std::vector<live365_hit>& hits, std::string& error)
{
    hits.clear();
    error.clear();

    json body = json::object();
    body["title"] = query;

    return search_request(body, abort, hits, error);
}

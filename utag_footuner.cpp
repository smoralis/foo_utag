#include "utag_ui.h"

#include <algorithm>
#include <mutex>
#include <string>
#include <vector>

// -----------------------------------------------------------------------------
// FooTuner Station Directory
//
// FooTuner Pro keeps its Station Directory in one JSON file,
//
//     <user-data>\\stations\\stations_catalog.json
//     { "version": 2, "updatedAt": "...", "count": N, "stations": [
//         { "id", "name", "url", "genre", "format", "bitrate", "tuneinId",
//           "reverse", "online", "folder", "m3u8", "logo" }, ... ] }
//
// where <user-data> is "<foobar2000 folder>\\user-data" for a portable install and
// "<profile folder>\\user-data" otherwise. When the preference "Add stations to the
// FooTuner Station Directory" is on, every .utag file that foo_utag creates for a
// stream is also entered there:
//
//   * url   the stream address (the .utag file's "@")
//   * m3u8  the .utag file itself. FooTuner plays a station from this path when it
//           exists, so the station then plays through foo_utag (with its tags and logo),
//           and FooTuner's "now playing" highlight finds the station by this path.
//   * a station that is already in the directory (same address, ignoring http/https,
//     a trailing slash and a default port) keeps its name and gets the new m3u8, and any
//     empty genre / format / bitrate / logo is filled in.
//
// Only an existing catalog is changed: without one, FooTuner has not been started yet
// and would seed its own starter list the first time it runs. The catalog is rewritten
// through a temporary file. Entries are collected for a moment and written together, so
// importing hundreds of stations rewrites the file once. FooTuner picks the new entries
// up the next time it reloads its catalog (it does so when it adds a station itself, and
// otherwise within about a minute of it next needing the list).
// -----------------------------------------------------------------------------

namespace
{
    struct pending_station
    {
        std::string name;
        std::string url;
        std::string genre;
        std::string format;
        std::string bitrate;
        std::string tuneinId;
        std::wstring utagPath;
    };

    std::mutex g_mutex;      // g_pending and g_timer
    std::mutex g_fileMutex;  // one catalog update at a time
    std::vector<pending_station> g_pending;
    HANDLE g_timer = nullptr;

    constexpr DWORD kCollectMilliseconds = 1500;

    std::string trim(const std::string& text)
    {
        const char* space = " \t\r\n";
        const size_t first = text.find_first_not_of(space);
        if (first == std::string::npos)
            return {};
        return text.substr(first, text.find_last_not_of(space) - first + 1);
    }

    // A value of a .utag record as text: a string, a number, or the items of a list.
    std::string text_of(const json& record, const char* key)
    {
        const auto it = record.find(key);
        if (it == record.end())
            return {};

        if (it->is_string())
            return trim(it->get<std::string>());

        if (it->is_number_integer())
            return std::to_string(it->get<long long>());

        if (it->is_number())
            return std::to_string(static_cast<long long>(it->get<double>()));

        if (it->is_array())
        {
            std::string joined;
            for (const json& item : *it)
            {
                const std::string part = item.is_string() ? trim(item.get<std::string>())
                    : (item.is_number_integer() ? std::to_string(item.get<long long>()) : std::string());

                if (part.empty())
                    continue;

                if (!joined.empty())
                    joined += ", ";
                joined += part;
            }
            return joined;
        }

        return {};
    }

    bool is_http_url(const std::string& url)
    {
        const std::string lower = lowercase_ascii(url);
        return lower.rfind("http://", 0) == 0 || lower.rfind("https://", 0) == 0;
    }

    // The same stream whatever the scheme, trailing slash or default port (FooTuner's rule).
    std::string station_key(const std::string& url)
    {
        std::string key = lowercase_ascii(trim(url));

        const bool https = key.rfind("https://", 0) == 0;
        const bool http = key.rfind("http://", 0) == 0;

        if (http || https)
            key.erase(0, https ? 8 : 7);

        const size_t hostEnd = key.find_first_of("/?#");
        std::string host = key.substr(0, hostEnd);
        const std::string rest = hostEnd == std::string::npos ? std::string() : key.substr(hostEnd);

        const std::string defaultPort = https ? ":443" : ":80";
        if (host.size() > defaultPort.size() &&
            host.compare(host.size() - defaultPort.size(), defaultPort.size(), defaultPort) == 0)
            host.erase(host.size() - defaultPort.size());

        key = host + rest;

        while (!key.empty() && key.back() == '/')
            key.pop_back();

        return key;
    }

    // FNV-1a, as FooTuner hashes a station address into an id.
    std::string short_hash(const std::string& text)
    {
        unsigned int h = 2166136261u;
        for (const unsigned char c : text)
        {
            h ^= c;
            h *= 16777619u;
        }

        char buffer[16] = {};
        sprintf_s(buffer, "%08x", h);
        return buffer;
    }

    bool starts_with_nocase(const std::wstring& text, const std::wstring& prefix)
    {
        return text.size() >= prefix.size() &&
            CompareStringOrdinal(text.c_str(), static_cast<int>(prefix.size()),
                prefix.c_str(), static_cast<int>(prefix.size()), TRUE) == CSTR_EQUAL;
    }

    // <user-data>\\stations\\stations_catalog.json, found the way FooTuner finds it.
    std::wstring catalog_path()
    {
        try
        {
            std::wstring profile = utf8_to_wide(to_native_windows_path(core_api::get_profile_path()));
            const std::wstring install = foobar_install_dir();

            while (!profile.empty() && (profile.back() == L'\\' || profile.back() == L'/'))
                profile.pop_back();

            // FooTuner: portable when the profile folder lies inside the foobar2000 folder.
            const bool portable = !install.empty() && starts_with_nocase(profile, install);
            const std::wstring base = portable ? install : profile;

            if (base.empty())
                return {};

            return base + L"\\user-data\\stations\\stations_catalog.json";
        }
        catch (...)
        {
            return {};
        }
    }

    bool read_file(const std::wstring& path, std::string& out)
    {
        const HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
            nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE)
            return false;

        out.clear();
        char buffer[65536];
        DWORD read = 0;
        while (ReadFile(file, buffer, sizeof(buffer), &read, nullptr) && read > 0)
            out.append(buffer, read);

        CloseHandle(file);

        if (out.size() >= 3 && static_cast<unsigned char>(out[0]) == 0xEF &&
            static_cast<unsigned char>(out[1]) == 0xBB && static_cast<unsigned char>(out[2]) == 0xBF)
            out.erase(0, 3);

        return true;
    }

    // Writes through a temporary file next to the target, then replaces the target.
    bool write_file_replacing(const std::wstring& path, const std::string& contents)
    {
        const std::wstring temporary = path + L".utag.tmp";

        const HANDLE file = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr,
            CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE)
            return false;

        DWORD written = 0;
        const BOOL ok = WriteFile(file, contents.data(), static_cast<DWORD>(contents.size()), &written, nullptr);
        CloseHandle(file);

        if (!ok || written != contents.size())
        {
            DeleteFileW(temporary.c_str());
            return false;
        }

        if (!MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        {
            DeleteFileW(temporary.c_str());
            return false;
        }

        return true;
    }

    std::string iso_now()
    {
        SYSTEMTIME t = {};
        GetSystemTime(&t);

        char buffer[40] = {};
        sprintf_s(buffer, "%04d-%02d-%02dT%02d:%02d:%02d.%03dZ",
            t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
        return buffer;
    }

    void fill_if_empty(json& station, const char* key, const std::string& value)
    {
        if (value.empty())
            return;

        const auto it = station.find(key);
        if (it == station.end() || !it->is_string() || it->get<std::string>().empty())
            station[key] = value;
    }

    // Enters a batch of stations in the catalog file.
    void write_batch(const std::vector<pending_station>& batch)
    {
        if (batch.empty())
            return;

        const std::wstring path = catalog_path();
        if (path.empty())
            return;

        std::lock_guard<std::mutex> lock(g_fileMutex);

        std::string text;
        if (!read_file(path, text))
            return; // no catalog: FooTuner has not made its own yet

        json catalog = json::parse(text, nullptr, false);
        if (catalog.is_discarded() || !catalog.is_object())
            return;

        const auto stationsIt = catalog.find("stations");
        if (stationsIt == catalog.end() || !stationsIt->is_array())
            return;

        json& stations = *stationsIt;
        bool changed = false;

        for (const pending_station& pending : batch)
        {
            const std::string key = station_key(pending.url);
            if (key.empty())
                continue;

            const std::wstring slash = pending.utagPath.find_last_of(L"\\/") == std::wstring::npos
                ? std::wstring() : pending.utagPath.substr(0, pending.utagPath.find_last_of(L"\\/"));

            const std::string utagPath = wide_to_utf8(pending.utagPath);
            const std::string folder = wide_to_utf8(slash);

            std::string logo;
            try
            {
                logo = wide_to_utf8(find_station_artwork(utagPath));
            }
            catch (...)
            {
            }

            // Already in the directory?
            json* existing = nullptr;
            for (json& station : stations)
            {
                if (station.is_object() && station_key(text_of(station, "url")) == key)
                {
                    existing = &station;
                    break;
                }
            }

            if (existing != nullptr)
            {
                (*existing)["m3u8"] = utagPath;
                (*existing)["folder"] = folder;
                (*existing)["online"] = true;
                fill_if_empty(*existing, "genre", pending.genre);
                fill_if_empty(*existing, "format", pending.format);
                fill_if_empty(*existing, "bitrate", pending.bitrate);
                fill_if_empty(*existing, "tuneinId", pending.tuneinId);
                fill_if_empty(*existing, "logo", logo);
            }
            else
            {
                json station = json::object();
                station["id"] = "utag_" + short_hash(key);
                station["name"] = pending.name;
                station["url"] = pending.url;
                station["genre"] = pending.genre.empty() ? std::string("Internet Radio") : pending.genre;
                station["format"] = pending.format;
                station["bitrate"] = pending.bitrate;
                station["tuneinId"] = pending.tuneinId;
                station["reverse"] = 0;
                station["online"] = true;
                station["folder"] = folder;
                station["m3u8"] = utagPath;
                station["logo"] = logo;

                stations.insert(stations.begin(), std::move(station)); // newest first, as FooTuner does
            }

            changed = true;
        }

        if (!changed)
            return;

        catalog["version"] = catalog.value("version", 2);
        catalog["updatedAt"] = iso_now();
        catalog["count"] = stations.size();

        write_file_replacing(path, catalog.dump(2));
    }

    // Takes what has been collected and writes it. Runs on a timer thread.
    void flush_pending()
    {
        std::vector<pending_station> batch;
        HANDLE timer = nullptr;

        {
            std::lock_guard<std::mutex> lock(g_mutex);
            batch.swap(g_pending);
            timer = g_timer;
            g_timer = nullptr;
        }

        if (timer != nullptr)
            DeleteTimerQueueTimer(nullptr, timer, nullptr);

        try
        {
            write_batch(batch);
        }
        catch (...)
        {
            // FooTuner's catalog is not ours: never let a problem there reach foobar2000.
        }
    }

    VOID CALLBACK flush_timer(PVOID, BOOLEAN)
    {
        flush_pending();
    }

    class footuner_initquit : public initquit
    {
    public:
        void on_quit() override
        {
            // Write what is still waiting, and make sure no timer runs after the DLL is gone.
            HANDLE timer = nullptr;
            {
                std::lock_guard<std::mutex> lock(g_mutex);
                timer = g_timer;
                g_timer = nullptr;
            }

            if (timer != nullptr)
                DeleteTimerQueueTimer(nullptr, timer, INVALID_HANDLE_VALUE); // waits for a running flush

            std::vector<pending_station> batch;
            {
                std::lock_guard<std::mutex> lock(g_mutex);
                batch.swap(g_pending);
            }

            try
            {
                write_batch(batch);
            }
            catch (...)
            {
            }
        }
    };

    initquit_factory_t<footuner_initquit> g_footuner_initquit;
}

// Called for every .utag file foo_utag writes; does nothing unless the preference is on.
void footuner_register_utag(const std::wstring& utagPath, const std::string& contents)
{
    try
    {
        if (!g_cfg_footuner_sync)
            return;

        const json parsed = json::parse(contents, nullptr, false);
        if (parsed.is_discarded())
            return;

        const json* record = &parsed;
        if (parsed.is_array())
        {
            if (parsed.empty())
                return;
            record = &parsed[0];
        }

        if (!record->is_object())
            return;

        pending_station station;
        station.url = text_of(*record, "@");

        if (!is_http_url(station.url)) // only streams are stations; a local file is not
            return;

        station.name = text_of(*record, "name");
        if (station.name.empty())
            station.name = text_of(*record, "title");

        if (station.name.empty())
        {
            const size_t slash = utagPath.find_last_of(L"\\/");
            std::wstring stem = slash == std::wstring::npos ? utagPath : utagPath.substr(slash + 1);
            const size_t dot = stem.find_last_of(L'.');
            if (dot != std::wstring::npos)
                stem.resize(dot);
            station.name = wide_to_utf8(stem);
        }

        station.genre = text_of(*record, "genre");
        station.format = text_of(*record, "codec");
        station.bitrate = text_of(*record, "bitrate");
        station.tuneinId = text_of(*record, "stream_tunein_id");
        station.utagPath = utagPath;

        std::lock_guard<std::mutex> lock(g_mutex);
        g_pending.push_back(std::move(station));

        if (g_timer == nullptr)
        {
            // Collect for a moment: an import writes many .utag files in a row.
            if (!CreateTimerQueueTimer(&g_timer, nullptr, flush_timer, nullptr,
                kCollectMilliseconds, 0, WT_EXECUTEONLYONCE | WT_EXECUTEDEFAULT))
                g_timer = nullptr;
        }
    }
    catch (...)
    {
    }
}

#include "utag_radio.h"
#include "utag_theme.h"
#include "utag_listview.h"

#include <algorithm>
#include <vector>

// -----------------------------------------------------------------------------
// File > Browse Radio Browser...
//
// Modeless window to look through radio-browser.info without typing filters:
// top lists (most clicked / most voted / trending / recently changed), or pick
// a tag, country, language or codec from the same filterable pickers used by
// the search window, or search by name. The stations found are listed; select
// some and press "Import selected" to create .utag files for them.
// -----------------------------------------------------------------------------

namespace
{
    constexpr int kIdRbbList = 1402;
    constexpr int kIdRbbStatus = 1403;
    constexpr int kIdRbbHome = 1404;
    constexpr int kIdRbbBack = 1405;
    constexpr int kIdRbbImport = 1406;
    constexpr int kIdRbbSearch = 1407; // inline search box (edit control)

    constexpr int kRbbListLimit = 100000;

    // Commands on the home level.
    enum home_action
    {
        act_none = 0,
        act_topclick,
        act_topvote,
        act_lastclick,
        act_lastchange,
        act_tag,
        act_country,
        act_language,
        act_codec,
        act_search_name
    };

    struct browse_entry
    {
        enum class kind_t
        {
            header,  // section title, not selectable
            note,    // informational text
            action,  // home level command
            station  // can be imported
        };

        kind_t kind = kind_t::note;
        std::string label;
        int action = 0;
        json station; // the Radio Browser station object
    };

    struct browse_level
    {
        std::string title;
        std::vector<browse_entry> entries;
        utag_sort_state sort; // column the stations are sorted by (header click)
        std::string filter;   // lower-cased text of the search box; narrows the list
        std::vector<size_t> view; // row shown in the list -> index in `entries`
    };

    // The window is modeless: state lives on the heap, freed in WM_NCDESTROY.
    struct browse_state
    {
        fb2k::CCoreDarkModeHooks darkHooks;
        std::vector<browse_level> stack; // [0] is the home level
        bool ignoreBoxChange = false;    // set while the box is cleared by the code
    };

    // ---- helpers -------------------------------------------------------------------

    // Never throws: window procedures must not let exceptions escape.
    std::wstring to_wide_safe(const std::string& text)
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

    // The status line starts with where you are in the directory (the levels below the
    // home level), then the message: "Countries  >  Germany  |  12 entries."
    void set_status(HWND dlg, const std::string& text)
    {
        std::string line = text;

        const auto* state = reinterpret_cast<const browse_state*>(GetWindowLongPtrW(dlg, DWLP_USER));

        if (state != nullptr && state->stack.size() > 1)
        {
            std::string path;

            for (size_t i = 1; i < state->stack.size(); ++i)
                path += (path.empty() ? "" : "  >  ") + state->stack[i].title;

            line = text.empty() ? path : path + "  |  " + text;
        }

        SetDlgItemTextW(dlg, kIdRbbStatus, to_wide_safe(line).c_str());
    }

    std::string trim_ascii(const std::string& text)
    {
        const char* ws = " \t\r\n";
        const size_t first = text.find_first_not_of(ws);
        if (first == std::string::npos)
            return {};
        const size_t last = text.find_last_not_of(ws);
        return text.substr(first, last - first + 1);
    }

    std::string station_text(const json& station, const char* key)
    {
        const auto it = station.find(key);
        if (it == station.end() || !it->is_string())
            return {};
        return trim_ascii(it->get<std::string>());
    }

    bool is_http_url(const std::string& url)
    {
        return url.rfind("http://", 0) == 0 || url.rfind("https://", 0) == 0;
    }

    // Builds the list row for a station; false if it can't be imported (no
    // name or no http(s) stream URL).
    bool make_station_entry(const json& station, browse_entry& out)
    {
        if (!station.is_object())
            return false;

        const std::string name = station_text(station, "name");
        std::string url = station_text(station, "url_resolved");
        if (url.empty())
            url = station_text(station, "url");

        if (name.empty() || !is_http_url(url))
            return false;

        std::string info = station_text(station, "codec");

        const auto bitrate = station.find("bitrate");
        if (bitrate != station.end() && bitrate->is_number() && bitrate->get<double>() > 0)
        {
            if (!info.empty())
                info += " ";
            info += std::to_string(static_cast<long long>(bitrate->get<double>())) + " kbps";
        }

        out.kind = browse_entry::kind_t::station;
        out.label = name;
        if (!info.empty())
            out.label += "  [" + info + "]";

        const std::string country = station_text(station, "countrycode");
        if (!country.empty())
            out.label += "  " + country;

        out.station = station;
        return true;
    }

    browse_entry make_header(const std::string& text)
    {
        browse_entry e;
        e.kind = browse_entry::kind_t::header;
        e.label = "-- " + text + " --";
        return e;
    }

    browse_entry make_action(const std::string& label, int action)
    {
        browse_entry e;
        e.kind = browse_entry::kind_t::action;
        e.label = label;
        e.action = action;
        return e;
    }

    std::vector<browse_entry> build_home_entries()
    {
        std::vector<browse_entry> home;
        home.push_back(make_header("Top lists"));
        home.push_back(make_action("> Most clicked", act_topclick));
        home.push_back(make_action("> Most voted", act_topvote));
        home.push_back(make_action("> Trending now (recently clicked)", act_lastclick));
        home.push_back(make_action("> Recently added or changed", act_lastchange));

        home.push_back(make_header("Browse by"));
        home.push_back(make_action("> Tag...", act_tag));
        home.push_back(make_action("> Country...", act_country));
        home.push_back(make_action("> Language...", act_language));
        home.push_back(make_action("> Codec...", act_codec));

        home.push_back(make_header("Search"));
        home.push_back(make_action("Search by name...", act_search_name));
        return home;
    }

    std::string search_path(const std::string& filters)
    {
        return "/json/stations/search?hidebroken=true&order=clickcount&reverse=true&limit=" +
            std::to_string(kRbbListLimit) + filters;
    }

    std::string top_path(const char* list)
    {
        return std::string("/json/stations/") + list + "/1000?hidebroken=true";
    }

    // ---- loading a station list ---------------------------------------------------------

    class radio_list_task : public threaded_process_callback
    {
    public:
        explicit radio_list_task(std::string path) : m_path(std::move(path)) {}

        void run(threaded_process_status& status, abort_callback& abort) override
        {
            status.set_item("Loading stations from Radio Browser...");

            try
            {
                std::string body;
                if (!radio_fetch(m_path, abort, body, m_error))
                    return;

                const json response = json::parse(body, nullptr, false);
                if (response.is_discarded() || !response.is_array())
                {
                    m_error = "unexpected response";
                    return;
                }

                for (const auto& station : response)
                {
                    browse_entry entry;
                    if (make_station_entry(station, entry))
                        m_entries.push_back(std::move(entry));
                }

                // Always ascending by station name (case-insensitive).
                std::stable_sort(m_entries.begin(), m_entries.end(),
                    [](const browse_entry& a, const browse_entry& b)
                    {
                        return compare_names(station_text(a.station, "name"),
                            station_text(b.station, "name")) < 0;
                    });

            }
            catch (const exception_aborted&)
            {
                throw;
            }
            catch (const std::exception& e)
            {
                m_error = e.what();
            }
            catch (...)
            {
                m_error = "unexpected error";
            }
        }

        void on_done(HWND, bool) override {}

        const std::string& error() const { return m_error; }
        std::vector<browse_entry> take_entries() { return std::move(m_entries); }

    private:
        std::string m_path;
        std::string m_error;
        std::vector<browse_entry> m_entries;
    };

    // ---- list handling -----------------------------------------------------------------

    // The country shown for a station: its name, or the code when the name is missing.
    std::string station_country(const json& station)
    {
        const std::string name = station_text(station, "country");
        return name.empty() ? station_text(station, "countrycode") : name;
    }

    // A whole-number field of a station (clickcount, votes); `shown` tells whether the
    // station has the field at all, so a missing value is left empty rather than 0.
    long long station_count(const json& station, const char* key, bool* shown = nullptr)
    {
        const auto it = station.find(key);
        const bool ok = it != station.end() && it->is_number();

        if (shown != nullptr)
            *shown = ok;

        return ok ? static_cast<long long>(it->get<double>()) : 0;
    }

    std::wstring count_text(const json& station, const char* key)
    {
        bool shown = false;
        const long long value = station_count(station, key, &shown);
        return shown ? std::to_wstring(value) : std::wstring();
    }

    // The columns of a row: a station fills them all; a menu line, section title or
    // note only has its text in the first one.
    std::vector<std::wstring> entry_cells(const browse_entry& e)
    {
        if (e.kind != browse_entry::kind_t::station)
            return { to_wide_safe(e.label) };

        const json& station = e.station;

        std::string bitrate;
        const auto bitrateIt = station.find("bitrate");
        if (bitrateIt != station.end() && bitrateIt->is_number() && bitrateIt->get<double>() > 0)
            bitrate = std::to_string(static_cast<long long>(bitrateIt->get<double>())) + " kbps";

        return {
            to_wide_safe(station_text(station, "name")),
            to_wide_safe(station_text(station, "codec")),
            to_wide_safe(bitrate),
            count_text(station, "clickcount"),
            count_text(station, "votes"),
            to_wide_safe(station_country(station)),
            to_wide_safe(station_text(station, "tags"))
        };
    }

    double station_bitrate(const json& station)
    {
        const auto it = station.find("bitrate");
        return (it != station.end() && it->is_number()) ? it->get<double>() : 0.0;
    }

    int compare_entries(const browse_entry& a, const browse_entry& b, int column)
    {
        switch (column)
        {
        case 0: return compare_names(station_text(a.station, "name"), station_text(b.station, "name"));
        case 1: return compare_names(station_text(a.station, "codec"), station_text(b.station, "codec"));
        case 2: // unknown bitrates (0) first when ascending
        {
            const double x = station_bitrate(a.station);
            const double y = station_bitrate(b.station);
            return x < y ? -1 : (x > y ? 1 : 0);
        }
        case 3: // clicks
        {
            const long long x = station_count(a.station, "clickcount");
            const long long y = station_count(b.station, "clickcount");
            return x < y ? -1 : (x > y ? 1 : 0);
        }
        case 4: // votes
        {
            const long long x = station_count(a.station, "votes");
            const long long y = station_count(b.station, "votes");
            return x < y ? -1 : (x > y ? 1 : 0);
        }
        case 5: return compare_names(station_country(a.station), station_country(b.station));
        case 6: return compare_names(station_text(a.station, "tags"), station_text(b.station, "tags"));
        default: return 0;
        }
    }

    // The text the live filter looks at: everything a station row shows.
    std::string entry_haystack(const browse_entry& e)
    {
        const json& s = e.station;
        return lowercase_ascii(station_text(s, "name") + " " + station_text(s, "codec") + " " +
            station_country(s) + " " + station_text(s, "countrycode") + " " + station_text(s, "tags"));
    }

    // Works out which entries the list shows. With text in the box only the stations
    // that contain every word are kept (menu lines, titles and notes are hidden).
    void rebuild_view(browse_level& level)
    {
        level.view.clear();
        const std::vector<std::string> terms = utag_filter_terms(level.filter);

        for (size_t i = 0; i < level.entries.size(); ++i)
        {
            const browse_entry& e = level.entries[i];
            if (!terms.empty() &&
                (e.kind != browse_entry::kind_t::station ||
                    !utag_filter_match(entry_haystack(e), terms)))
                continue;

            level.view.push_back(i);
        }
    }

    void refresh(HWND dlg, browse_state& state)
    {
        const HWND list = GetDlgItem(dlg, kIdRbbList);
        browse_level& level = state.stack.back();

        rebuild_view(level);

        SendMessageW(list, WM_SETREDRAW, FALSE, 0);
        utag_listview_clear(list);
        for (const size_t i : level.view)
            utag_listview_append(list, entry_cells(level.entries[i]));
        utag_listview_show_sort(list, level.sort);
        SendMessageW(list, WM_SETREDRAW, TRUE, 0);
        InvalidateRect(list, nullptr, TRUE);

        const BOOL canGoBack = state.stack.size() > 1 ? TRUE : FALSE;
        EnableWindow(GetDlgItem(dlg, kIdRbbBack), canGoBack);
        EnableWindow(GetDlgItem(dlg, kIdRbbHome), canGoBack);
    }

    // Indexes into level.entries of the selected rows (the list may be filtered).
    std::vector<int> selected_indices(HWND dlg, const browse_state& state)
    {
        const browse_level& level = state.stack.back();
        std::vector<int> result;

        for (const int row : utag_listview_selected(GetDlgItem(dlg, kIdRbbList)))
        {
            if (row >= 0 && static_cast<size_t>(row) < level.view.size())
                result.push_back(static_cast<int>(level.view[static_cast<size_t>(row)]));
        }

        return result;
    }

    // Header click: sort the stations of this list by that column (again: reverse).
    // Menu lines and notes stay where they are; the selection moves with its rows.
    void sort_by_column(HWND dlg, browse_state& state, int column)
    {
        browse_level& level = state.stack.back();

        const auto isStation = [](const browse_entry& e)
        {
            return e.kind == browse_entry::kind_t::station;
        };

        if (column < 0 || column > 4 ||
            std::count_if(level.entries.begin(), level.entries.end(), isStation) < 2)
            return;

        const std::vector<int> selected = selected_indices(dlg, state);

        utag_sort_click(level.sort, column);
        const std::vector<size_t> order =
            utag_sort_rows(level.entries, level.sort, isStation, compare_entries);

        std::vector<size_t> newIndex(order.size());
        for (size_t n = 0; n < order.size(); ++n)
            newIndex[order[n]] = n;

        std::vector<int> moved;
        for (const int row : selected)
        {
            if (row >= 0 && static_cast<size_t>(row) < newIndex.size())
                moved.push_back(static_cast<int>(newIndex[static_cast<size_t>(row)]));
        }

        refresh(dlg, state);
        utag_listview_select(GetDlgItem(dlg, kIdRbbList),
            utag_rows_of_entries(state.stack.back().view, moved));
    }

    // Empties the box without triggering the live filter. Called when a list is
    // opened or left, so the text typed for one list never filters another.
    void clear_search_box(HWND dlg, browse_state& state)
    {
        state.ignoreBoxChange = true;
        SetDlgItemTextW(dlg, kIdRbbSearch, L"");
        state.ignoreBoxChange = false;
        state.stack.back().filter.clear();
    }

    // Loads `path` (modal progress window, abortable) and shows the stations
    // as a new level.
    // Returns true when the new level was added.
    bool push_stations(HWND dlg, browse_state& state, const std::string& title,
        const std::string& path)
    {
        service_ptr_t<radio_list_task> task = new service_impl_t<radio_list_task>(path);

        // flag_show_delayed: the progress window only appears if loading is slow.
        const bool completed = utag_run_modal(
            task,
            threaded_process::flag_show_abort | threaded_process::flag_show_delayed,
            dlg,
            "Loading stations from Radio Browser...");

        if (!IsWindow(dlg))
            return false;

        if (!completed)
        {
            set_status(dlg, "Cancelled.");
            return false;
        }

        if (!task->error().empty())
        {
            set_status(dlg, "Could not load stations: " + task->error());
            return false;
        }

        browse_level level;
        level.title = title;
        level.entries = task->take_entries();
        level.sort.column = 0; // the list arrives sorted by name

        if (level.entries.empty())
        {
            browse_entry note;
            note.kind = browse_entry::kind_t::note;
            note.label = "(no stations found)";
            level.entries.push_back(std::move(note));
        }

        state.stack.push_back(std::move(level));
        clear_search_box(dlg, state);
        refresh(dlg, state);
        set_status(dlg, std::to_string(state.stack.back().entries.size()) + " entries.");
        return true;
    }

    // ---- search box -------------------------------------------------------------------------

    std::string read_search_box(HWND dlg)
    {
        wchar_t buf[512] = {};
        GetDlgItemTextW(dlg, kIdRbbSearch, buf, _countof(buf));

        std::string text;
        try
        {
            text = wide_to_utf8(buf);
        }
        catch (...)
        {
            return {};
        }

        const char* ws = " \t\r\n";
        const size_t first = text.find_first_not_of(ws);
        if (first == std::string::npos)
            return {};
        return text.substr(first, text.find_last_not_of(ws) - first + 1);
    }

    // Live filter: the box narrows the stations of the list being shown. The home
    // list has nothing to filter, so the text there is only for a name search.
    void apply_filter(HWND dlg, browse_state& state)
    {
        if (state.stack.size() < 2)
            return;

        browse_level& level = state.stack.back();
        const std::string text = lowercase_ascii(read_search_box(dlg));
        if (text == level.filter)
            return;

        const std::vector<int> selected = selected_indices(dlg, state); // entry indexes
        level.filter = text;
        refresh(dlg, state);
        utag_listview_select(GetDlgItem(dlg, kIdRbbList),
            utag_rows_of_entries(level.view, selected));

        if (text.empty())
            set_status(dlg, std::to_string(level.entries.size()) + " entries.");
        else
            set_status(dlg, std::to_string(level.view.size()) + " of " +
                std::to_string(level.entries.size()) + " entries match. Press Enter to search Radio Browser instead.");
    }

    // Searches Radio Browser for station names containing the text in the box.
    // A new search while a search result is showing replaces it, so Back still
    // returns to the list the search was started from.
    void run_name_search(HWND dlg, browse_state& state)
    {
        const std::string value = read_search_box(dlg);
        if (value.empty())
        {
            set_status(dlg, "Type a station name in the search box and press Enter.");
            return;
        }

        const bool wasSearch = state.stack.size() > 1 &&
            state.stack.back().title.rfind("Search: ", 0) == 0;

        if (push_stations(dlg, state, "Search: " + value,
            search_path("&name=" + percent_encode(value))) && wasSearch)
        {
            state.stack.erase(state.stack.end() - 2);
            refresh(dlg, state);
        }
    }

    // ---- commands ---------------------------------------------------------------------------

    void run_action(HWND dlg, browse_state& state, int action)
    {
        std::string value;

        switch (action)
        {
        case act_topclick:
            push_stations(dlg, state, "Most clicked", top_path("topclick"));
            break;
        case act_topvote:
            push_stations(dlg, state, "Most voted", top_path("topvote"));
            break;
        case act_lastclick:
            push_stations(dlg, state, "Trending now", top_path("lastclick"));
            break;
        case act_lastchange:
            push_stations(dlg, state, "Recently changed", top_path("lastchange"));
            break;

        case act_tag:
            if (radio_pick_tag(dlg, value) && !value.empty())
                push_stations(dlg, state, "Tag: " + value,
                    search_path("&tag=" + percent_encode(value) + "&tagExact=true"));
            break;

        case act_country:
            if (radio_pick_country(dlg, value) && !value.empty())
                push_stations(dlg, state, "Country: " + value,
                    search_path("&countrycode=" + percent_encode(value)));
            break;

        case act_language:
            if (radio_pick_language(dlg, value) && !value.empty())
                push_stations(dlg, state, "Language: " + value,
                    search_path("&language=" + percent_encode(value) + "&languageExact=true"));
            break;

        case act_codec:
            if (radio_pick_codec(dlg, value) && !value.empty())
                push_stations(dlg, state, "Codec: " + value,
                    search_path("&codec=" + percent_encode(value) + "&codecExact=true"));
            break;

        case act_search_name:
            // "Search by name..." moves to the search box instead of opening a popup.
            SetFocus(GetDlgItem(dlg, kIdRbbSearch));
            SendDlgItemMessageW(dlg, kIdRbbSearch, EM_SETSEL, 0, -1);
            set_status(dlg, "Type a station name in the search box and press Enter.");
            break;

        default:
            break;
        }
    }

    void import_selected(HWND dlg, browse_state& state)
    {
        const browse_level& level = state.stack.back();

        std::vector<json> stations;
        for (const int index : selected_indices(dlg, state))
        {
            if (index < 0 || static_cast<size_t>(index) >= level.entries.size())
                continue;

            const browse_entry& e = level.entries[static_cast<size_t>(index)];
            if (e.kind == browse_entry::kind_t::station)
                stations.push_back(e.station);
        }

        if (stations.empty())
        {
            set_status(dlg, "Select one or more stations first.");
            return;
        }

        // May ask for the default folder the first time.
        std::wstring parentFolder;
        EnableWindow(dlg, FALSE);
        const bool haveFolder = get_default_folder(parentFolder, false);
        EnableWindow(dlg, TRUE);
        if (!haveFolder)
            return;

        const std::string description = state.stack.size() > 1
            ? "Radio Browser - " + level.title
            : std::string("Radio Browser");

        const size_t count = stations.size();
        radio_start_import_stations("Radio Browser", description, std::move(stations), parentFolder, true);
        set_status(dlg, "Importing " + std::to_string(count) + " station(s)...");
    }

    void open_selected(HWND dlg, browse_state& state)
    {
        const std::vector<int> selected = selected_indices(dlg, state);
        const browse_level& level = state.stack.back();

        if (selected.empty() || selected[0] < 0 ||
            static_cast<size_t>(selected[0]) >= level.entries.size())
        {
            set_status(dlg, "Select an entry first.");
            return;
        }

        // Copy: pushing a level may reallocate the stack.
        const browse_entry::kind_t kind = level.entries[static_cast<size_t>(selected[0])].kind;
        const int action = level.entries[static_cast<size_t>(selected[0])].action;

        switch (kind)
        {
        case browse_entry::kind_t::action:
            run_action(dlg, state, action);
            break;

        case browse_entry::kind_t::station:
            import_selected(dlg, state);
            break;

        default:
            set_status(dlg, "Nothing to open here.");
            break;
        }
    }

    // ---- window ----------------------------------------------------------------------------------

    INT_PTR CALLBACK radio_browse_proc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
    {
        auto* state = reinterpret_cast<browse_state*>(GetWindowLongPtrW(dlg, DWLP_USER));

        switch (msg)
        {
        case WM_INITDIALOG:
        {
            state = reinterpret_cast<browse_state*>(lp);
            SetWindowLongPtrW(dlg, DWLP_USER, lp);

            state->darkHooks.AddDialogWithControls(dlg);
            {
                // The result table: columns like the All tab, in the UI's colors and font.
                static const utag_lv_column columns[] = {
                    { L"Name", 170, false }, { L"Codec", 40, false }, { L"Bitrate", 46, true },
                    { L"Clicks", 40, true }, { L"Votes", 36, true },
                    { L"Country", 70, false }, { L"Tags", 120, false }
                };
                utag_listview_create(dlg, kIdRbbList, 8, 24, 504, 166, columns, _countof(columns),
                    utag_pane_columns_load(dlg, utag_pane_columns::radio_browser));
            }

            browse_level home;
            home.title = "Radio Browser";
            home.entries = build_home_entries();
            state->stack.push_back(std::move(home));

            refresh(dlg, *state);
            set_status(dlg, "Open a list or search. Select stations and press Import selected.");
            SendDlgItemMessageW(dlg, kIdRbbSearch, EM_SETCUEBANNER, TRUE,
                reinterpret_cast<LPARAM>(L"Type to filter this list, or press Enter to search Radio Browser"));
            SetFocus(GetDlgItem(dlg, kIdRbbList));
            return FALSE; // focus set manually
        }

        case WM_COMMAND:
        {
            if (state == nullptr)
                break;

            const int id = LOWORD(wp);
            const int code = HIWORD(wp);

            if (id == kIdRbbSearch)
            {
                // Typing narrows the list; the server search still runs on Enter.
                if (code == EN_CHANGE && !state->ignoreBoxChange)
                    apply_filter(dlg, *state);
                return TRUE;
            }

            {
                const bool inSearch = GetFocus() == GetDlgItem(dlg, kIdRbbSearch);
                if (id == IDCANCEL && inSearch && !read_search_box(dlg).empty())
                {
                    SetDlgItemTextW(dlg, kIdRbbSearch, L""); // Esc clears the box first
                    return TRUE;
                }
                if (id == IDOK && inSearch)
                {
                    run_name_search(dlg, *state);
                    return TRUE;
                }
            }

            if (id == IDCANCEL)
            {
                utag_search_window_close(dlg);
                return TRUE;
            }

            if (id == IDOK || (id == kIdRbbList && code == LBN_DBLCLK))
            {
                open_selected(dlg, *state);
                return TRUE;
            }

            if (id == kIdRbbBack && state->stack.size() > 1)
            {
                state->stack.pop_back();
                clear_search_box(dlg, *state);
                refresh(dlg, *state);
                set_status(dlg, "");
                return TRUE;
            }

            if (id == kIdRbbHome && state->stack.size() > 1)
            {
                state->stack.resize(1);
                clear_search_box(dlg, *state);
                refresh(dlg, *state);
                set_status(dlg, "");
                return TRUE;
            }

            if (id == kIdRbbImport)
            {
                import_selected(dlg, *state);
                return TRUE;
            }

            break;
        }

        case WM_NOTIFY:
        {
            // Double-click on a row: the same as Open / Import selected.
            const NMHDR* notification = reinterpret_cast<const NMHDR*>(lp);
            if (notification != nullptr && notification->idFrom == kIdRbbList &&
                notification->code == NM_DBLCLK)
            {
                SendMessageW(dlg, WM_COMMAND, MAKEWPARAM(IDOK, 0), 0);
                return TRUE;
            }
            if (notification != nullptr && state != nullptr &&
                notification->idFrom == kIdRbbList && notification->code == LVN_COLUMNCLICK)
            {
                sort_by_column(dlg, *state, reinterpret_cast<const NMLISTVIEW*>(lp)->iSubItem);
                return TRUE;
            }
            break;
        }

        case WM_DESTROY:
        {
            const std::string widths = utag_listview_widths_text(GetDlgItem(dlg, kIdRbbList));
            if (!widths.empty())
                utag_pane_columns_save(dlg, utag_pane_columns::radio_browser, widths.c_str());
            break;
        }

        case WM_NCDESTROY:
            SetWindowLongPtrW(dlg, DWLP_USER, 0);
            delete state;
            break;

        default:
            break;
        }

        return FALSE;
    }

    // Creates the Radio Browser pane: a child dialog of the unified Search window.
    HWND create_radio_browse_pane(HWND parent)
    {
        constexpr WORD kButton = 0x0080, kEdit = 0x0081, kStatic = 0x0082, kListBox = 0x0083;

        dialog_template t;
        t.begin(WS_CHILD | DS_CONTROL,
            0, 0, kUtagPaneWidth, kUtagPaneHeight, L"", L"Segoe UI", 8);

        t.item(kEdit, ES_AUTOHSCROLL | WS_BORDER | WS_TABSTOP,
            8, 7, 504, 13, kIdRbbSearch, L"");
        t.item(kStatic, SS_LEFT | SS_ENDELLIPSIS, 8, 194, 504, 10, kIdRbbStatus, L"");

        t.item(kButton, BS_PUSHBUTTON | WS_TABSTOP, 8, 212, 40, 14, kIdRbbHome, L"Home");
        t.item(kButton, BS_PUSHBUTTON | WS_TABSTOP, 52, 212, 40, 14, kIdRbbBack, L"< Back");
        t.item(kButton, BS_PUSHBUTTON | WS_TABSTOP, 96, 212, 40, 14, IDOK, L"Open");
        t.item(kButton, BS_PUSHBUTTON | WS_TABSTOP, 140, 212, 80, 14, kIdRbbImport, L"Import selected");

        auto* state = new browse_state;
        const HWND dlg = CreateDialogIndirectParamW(
            core_api::get_my_instance(), t.data(), parent,
            radio_browse_proc, reinterpret_cast<LPARAM>(state));

        if (dlg == nullptr)
        {
            delete state;
            return nullptr;
        }

        return dlg;
    }
}

HWND utag_create_radio_browse_pane(HWND parent)
{
    return create_radio_browse_pane(parent);
}
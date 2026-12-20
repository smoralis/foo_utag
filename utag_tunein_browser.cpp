#include "utag_tunein.h"
#include "utag_theme.h"
#include "utag_listview.h"

#include <algorithm>
#include <map>
#include <set>
#include <vector>

// -----------------------------------------------------------------------------
// File > Browse TuneIn...
//
// Modeless window to walk TuneIn the way the footuner script's menu does:
// categories, genres, location/language, your presets, searches, recommendations
// by artists and recommendations for the playing station. Tick one or more
// stations and press "Import selected" to create .utag files for them.
// -----------------------------------------------------------------------------

namespace
{
    constexpr int kIdTbList = 1302;
    constexpr int kIdTbStatus = 1303;
    constexpr int kIdTbHome = 1304;
    constexpr int kIdTbBack = 1305;
    constexpr int kIdTbImport = 1306;
    constexpr int kIdTbMode = 1307;   // search type drop-down
    constexpr int kIdTbSearch = 1308; // inline search box (edit control)
    constexpr int kIdTbLocations = 1309; // "Locations" button

    // Order of the entries in the search type drop-down.
    enum search_mode { mode_station = 0, mode_artist, mode_song, mode_recommend };

    // Commands on the home level.
    enum home_action
    {
        act_none = 0,
        act_genres,
        act_presets,
        act_username,
        act_search_station,
        act_search_artist,
        act_search_song,
        act_recommend,
        act_station_recs
    };

    struct tunein_level
    {
        std::string title;
        std::vector<tunein_entry> entries;
        bool fromSearchBox = false; // result of a search typed in the search box
        utag_sort_state sort;       // column the stations are sorted by (header click)
        std::string filter;         // lower-cased text of the search box; narrows the list
        std::vector<size_t> view;   // row shown in the list -> index in `entries`
    };

    // The window is modeless: state lives on the heap, freed in WM_NCDESTROY.
    struct tunein_browser_state
    {
        fb2k::CCoreDarkModeHooks darkHooks;
        std::vector<tunein_level> stack; // [0] is the home level
        bool ignoreBoxChange = false;    // set while the box is cleared by the code
        std::map<std::string, std::string> locations; // guide id -> "City, Country"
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

        const auto* state = reinterpret_cast<const tunein_browser_state*>(GetWindowLongPtrW(dlg, DWLP_USER));

        if (state != nullptr && state->stack.size() > 1)
        {
            std::string path;

            for (size_t i = 1; i < state->stack.size(); ++i)
                path += (path.empty() ? "" : "  >  ") + state->stack[i].title;

            line = text.empty() ? path : path + "  |  " + text;
        }

        SetDlgItemTextW(dlg, kIdTbStatus, to_wide_safe(line).c_str());
    }

    tunein_entry make_link(const std::string& label, const std::string& pathAndQuery)
    {
        tunein_entry e;
        e.kind = tunein_entry::kind_t::link;
        e.name = label;
        e.label = "> " + label;
        e.url = tunein_url(pathAndQuery);
        return e;
    }

    tunein_entry make_action(const std::string& label, int action)
    {
        tunein_entry e;
        e.kind = tunein_entry::kind_t::action;
        e.name = label;
        e.label = label;
        e.action = action;
        return e;
    }

    tunein_entry make_header(const std::string& text)
    {
        tunein_entry e;
        e.kind = tunein_entry::kind_t::header;
        e.name = text;
        e.label = "-- " + text + " --";
        return e;
    }

    std::string saved_username()
    {
        return ti_trim(g_cfg_tunein_username.get_ptr());
    }

    std::vector<tunein_entry> build_home_entries()
    {
        const std::string user = saved_username();

        std::vector<tunein_entry> home;
        home.push_back(make_header("Browse"));
        home.push_back(make_link("Local", "Browse.ashx?c=local&partnerId=1&render=json"));
        home.push_back(make_link("Music", "Browse.ashx?c=music&partnerId=1&render=json"));
        home.push_back(make_link("Sports", "Browse.ashx?c=sports&partnerId=1&render=json"));
        home.push_back(make_link("Talk", "Browse.ashx?c=talk&partnerId=1&render=json"));
        home.push_back(make_link("By location", "Browse.ashx?c=world&partnerId=1&render=json"));
        home.push_back(make_link("By language", "Browse.ashx?c=lang&partnerId=1&render=json"));
        home.push_back(make_link("Best", "Browse.ashx?c=best&partnerId=1&render=json"));
        home.push_back(make_link("Popular", "Browse.ashx?c=popular&partnerId=1&render=json"));

        tunein_entry genres = make_action("Genres", act_genres);
        genres.label = "> Genres";
        home.push_back(std::move(genres));

        home.push_back(make_header("Your stations"));
        home.push_back(make_action(
            user.empty() ? "My presets (set your username first)" : "My presets: " + user,
            act_presets));
        home.push_back(make_action("Set TuneIn username...", act_username));

        home.push_back(make_header("Search and recommendations"));
        home.push_back(make_action("Search stations...", act_search_station));
        home.push_back(make_action("Search by artist...", act_search_artist));
        home.push_back(make_action("Search by song title...", act_search_song));
        home.push_back(make_action("Recommended stations for a list of artists...", act_recommend));
        home.push_back(make_action("Recommendations for the playing station", act_station_recs));
        return home;
    }

    // TuneIn id of the playing track, if it came from a TuneIn import.
    std::string playing_tunein_id()
    {
        try
        {
            static_api_ptr_t<playback_control> playback;
            static_api_ptr_t<titleformat_compiler> compiler;

            service_ptr_t<titleformat_object> script;
            compiler->compile_safe(script, "[%stream_tunein_id%]");

            pfc::string8 id;
            if (!playback->playback_format_title(nullptr, id, script, nullptr,
                playback_control::display_level_all))
                return {};

            return ti_trim(id.get_ptr());
        }
        catch (...)
        {
            return {};
        }
    }

    // The order of the Type column: stations, then other playable types (shows,
    // topics...), then browse lines (categories), then anything else.
    int kind_rank(const tunein_entry& e)
    {
        switch (e.kind)
        {
        case tunein_entry::kind_t::station:
            return (e.item.empty() || e.item == "station") ? 0 : 1;
        case tunein_entry::kind_t::link:
            return 2;
        default:
            return 3;
        }
    }

    // Results are listed by kind (stations, then browse lines), and ascending by name
    // (case-insensitive) within each kind. A list without stations keeps its section
    // headings in place and sorts the entries inside each section.
    void sort_entries(std::vector<tunein_entry>& entries)
    {
        // A list that has stations in it is sorted as one list, so every station is
        // above every browse line (the sections of such a list would otherwise each
        // be sorted on their own, and stations and browse lines would alternate). The
        // Type column still says what each row is, so the section titles are dropped.
        const bool anyStation = std::any_of(entries.begin(), entries.end(),
            [](const tunein_entry& e) { return e.kind == tunein_entry::kind_t::station; });

        if (anyStation)
        {
            entries.erase(std::remove_if(entries.begin(), entries.end(),
                              [](const tunein_entry& e)
                              { return e.kind == tunein_entry::kind_t::header; }),
                entries.end());

            std::stable_sort(entries.begin(), entries.end(),
                [](const tunein_entry& a, const tunein_entry& b)
                {
                    const int ra = kind_rank(a);
                    const int rb = kind_rank(b);
                    if (ra != rb)
                        return ra < rb;

                    return compare_names(a.name, b.name) < 0;
                });
            return;
        }

        auto runStart = entries.begin();

        for (auto it = entries.begin();; ++it)
        {
            if (it == entries.end() || it->kind == tunein_entry::kind_t::header)
            {
                std::stable_sort(runStart, it,
                    [](const tunein_entry& a, const tunein_entry& b)
                    {
                        const int ra = kind_rank(a);
                        const int rb = kind_rank(b);
                        if (ra != rb)
                            return ra < rb;

                        return compare_names(a.name, b.name) < 0;
                    });

                if (it == entries.end())
                    break;

                runStart = it + 1;
            }
        }
    }

    // ---- loading a level -----------------------------------------------------------------

    class tunein_level_task : public threaded_process_callback
    {
    public:
        tunein_level_task(std::string url, bool genres)
            : m_url(std::move(url)), m_genres(genres) {
        }

        void run(threaded_process_status& status, abort_callback& abort) override
        {
            status.set_item("Loading from TuneIn...");

            try
            {
                // TuneIn returns a long list in pages (about 25 rows each); the last row of
                // a page is a link with the key "nextStations". Follow those links so the
                // whole list is shown, not just the first page. The link itself is not listed.
                constexpr int kMaxPages = 40;

                std::string url = m_url;
                std::set<std::string> seenPages;
                std::set<std::string> seenStations;

                for (int page = 0; page < kMaxPages; ++page)
                {
                    abort.check();

                    json response;
                    std::string error;
                    if (!tunein_fetch_json(url, abort, response, error))
                    {
                        if (page == 0)
                            m_error = error; // a later page failing keeps what was loaded
                        break;
                    }

                    if (page == 0)
                        m_title = tunein_head_title(response);

                    const auto body = response.find("body");
                    if (body == response.end() || !body->is_array())
                    {
                        if (page == 0)
                            m_error = "unexpected response";
                        break;
                    }

                    std::vector<tunein_entry> found;
                    if (m_genres)
                        tunein_parse_genres(*body, found);
                    else
                        tunein_parse_entries(*body, found);

                    std::string nextUrl;
                    for (auto& e : found)
                    {
                        if (e.key == "nextStations")
                        {
                            nextUrl = e.url;
                            continue;
                        }

                        // The same station is not listed twice when pages overlap.
                        if (e.kind == tunein_entry::kind_t::station && !e.guideId.empty() &&
                            !seenStations.insert(e.guideId).second)
                            continue;

                        m_entries.push_back(std::move(e));
                    }

                    status.set_item(("Loading from TuneIn... " +
                        std::to_string(m_entries.size()) + " entries").c_str());

                    if (m_genres || nextUrl.empty() || !seenPages.insert(nextUrl).second)
                        break;

                    url = nextUrl;
                }

                if (m_error.empty())
                    sort_entries(m_entries);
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
        const std::string& title() const { return m_title; }
        std::vector<tunein_entry> take_entries() { return std::move(m_entries); }

    private:
        std::string m_url;
        bool m_genres;
        std::string m_error;
        std::string m_title;
        std::vector<tunein_entry> m_entries;
    };

    // ---- station locations ---------------------------------------------------------------
    //
    // A list from TuneIn does not say where a station is. Describe.ashx does, one
    // station per request, so this is only done on request ("Locations" button).

    class tunein_location_task : public threaded_process_callback
    {
    public:
        explicit tunein_location_task(std::vector<std::string> ids) : m_ids(std::move(ids)) {}

        void run(threaded_process_status& status, abort_callback& abort) override
        {
            try
            {
                for (size_t i = 0; i < m_ids.size(); ++i)
                {
                    abort.check();
                    status.set_progress(i, m_ids.size());
                    status.set_item(("Looking up station locations (" + std::to_string(i + 1) +
                        " of " + std::to_string(m_ids.size()) + ")...").c_str());

                    json response;
                    std::string error;
                    std::string location;

                    if (tunein_fetch_json(
                            tunein_url("Describe.ashx?id=" + percent_encode(m_ids[i]) +
                                "&partnerId=1&render=json"),
                            abort, response, error))
                    {
                        const auto body = response.find("body");
                        if (body != response.end() && body->is_array())
                        {
                            for (const auto& item : *body)
                            {
                                if (!item.is_object())
                                    continue;

                                const json* source = &item;
                                const auto nested = item.find("station");
                                if (nested != item.end() && nested->is_object())
                                    source = &(*nested);

                                const auto it = source->find("location");
                                if (it != source->end() && it->is_string())
                                {
                                    location = ti_trim(it->get<std::string>());
                                    break;
                                }
                            }
                        }
                    }

                    // An empty value is kept, so a station without a location is not asked again.
                    m_result[m_ids[i]] = location;
                }
            }
            catch (const exception_aborted&)
            {
                m_aborted = true; // keep what was found so far
            }
            catch (...)
            {
            }
        }

        void on_done(HWND, bool) override {}

        std::map<std::string, std::string> take_result() { return std::move(m_result); }

    private:
        std::vector<std::string> m_ids;
        std::map<std::string, std::string> m_result;
        bool m_aborted = false;
    };

    // ---- list handling -----------------------------------------------------------------------

    // The columns of a row: the text shown for it, and what kind of entry it is.
    std::string location_of(const tunein_entry& e, const std::map<std::string, std::string>& locations)
    {
        const auto it = locations.find(e.guideId);
        return it == locations.end() ? std::string() : it->second;
    }

    std::vector<std::wstring> entry_cells(const tunein_entry& e,
        const std::map<std::string, std::string>& locations)
    {
        if (e.kind == tunein_entry::kind_t::station)
        {
            const std::string type = e.item.empty() ? std::string("station") : e.item;
            const std::string bitrate = e.bitrate.empty() || e.bitrate == "0"
                ? std::string() : e.bitrate + " kbps";
            const std::string reliability = e.reliability.empty() ? std::string() : e.reliability + "%";

            return { to_wide_safe(e.name), to_wide_safe(type), to_wide_safe(e.formats),
                to_wide_safe(bitrate), to_wide_safe(reliability),
                to_wide_safe(location_of(e, locations)), to_wide_safe(e.playing) };
        }

        return { to_wide_safe(e.label), to_wide_safe(e.kind == tunein_entry::kind_t::link
            ? std::string("browse") : std::string()) };
    }

    // The text of the Type column for a station.
    std::string entry_type(const tunein_entry& e)
    {
        return e.item.empty() ? std::string("station") : e.item;
    }

    // Numbers compare as numbers; unknown (empty) values come first when ascending.
    int compare_numbers(const std::string& a, const std::string& b)
    {
        const long x = std::atol(a.c_str());
        const long y = std::atol(b.c_str());
        return x < y ? -1 : (x > y ? 1 : 0);
    }

    int compare_entries(const tunein_entry& a, const tunein_entry& b, int column,
        const std::map<std::string, std::string>& locations)
    {
        switch (column)
        {
        case 1: return compare_names(entry_type(a), entry_type(b));
        case 2: return compare_names(a.formats, b.formats);
        case 3: return compare_numbers(a.bitrate, b.bitrate);
        case 4: return compare_numbers(a.reliability, b.reliability);
        case 5: return compare_names(location_of(a, locations), location_of(b, locations));
        case 6: return compare_names(a.playing, b.playing);
        default: return compare_names(a.name.empty() ? a.label : a.name,
                                      b.name.empty() ? b.label : b.name);
        }
    }

    // Works out which entries the list shows. With text in the box, stations and
    // categories that contain every word are kept; a section title stays only while
    // something under it matches. Notes and commands are hidden.
    std::string entry_haystack(const tunein_entry& e,
        const std::map<std::string, std::string>& locations)
    {
        return lowercase_ascii(e.label + " " + e.formats + " " + e.playing + " " +
            location_of(e, locations));
    }

    void rebuild_view(tunein_level& level, const std::map<std::string, std::string>& locations)
    {
        level.view.clear();
        const std::vector<std::string> terms = utag_filter_terms(level.filter);

        if (terms.empty())
        {
            for (size_t i = 0; i < level.entries.size(); ++i)
                level.view.push_back(i);
            return;
        }

        size_t pendingHeader = static_cast<size_t>(-1);

        for (size_t i = 0; i < level.entries.size(); ++i)
        {
            const tunein_entry& e = level.entries[i];

            if (e.kind == tunein_entry::kind_t::header)
            {
                pendingHeader = i;
                continue;
            }

            if ((e.kind != tunein_entry::kind_t::station &&
                    e.kind != tunein_entry::kind_t::link) ||
                !utag_filter_match(entry_haystack(e, locations), terms))
                continue;

            if (pendingHeader != static_cast<size_t>(-1))
            {
                level.view.push_back(pendingHeader);
                pendingHeader = static_cast<size_t>(-1);
            }

            level.view.push_back(i);
        }
    }

    void refresh(HWND dlg, tunein_browser_state& state)
    {
        const HWND list = GetDlgItem(dlg, kIdTbList);
        tunein_level& level = state.stack.back();

        rebuild_view(level, state.locations);

        SendMessageW(list, WM_SETREDRAW, FALSE, 0);
        utag_listview_clear(list);
        for (const size_t i : level.view)
            utag_listview_append(list, entry_cells(level.entries[i], state.locations));
        utag_listview_show_sort(list, level.sort);
        SendMessageW(list, WM_SETREDRAW, TRUE, 0);
        InvalidateRect(list, nullptr, TRUE);

        const BOOL canGoBack = state.stack.size() > 1 ? TRUE : FALSE;
        EnableWindow(GetDlgItem(dlg, kIdTbBack), canGoBack);
        EnableWindow(GetDlgItem(dlg, kIdTbHome), canGoBack);
    }

    // Indexes into level.entries of the selected rows (the list may be filtered).
    std::vector<int> selected_indices(HWND dlg, const tunein_browser_state& state)
    {
        const tunein_level& level = state.stack.back();
        std::vector<int> result;

        for (const int row : utag_listview_selected(GetDlgItem(dlg, kIdTbList)))
        {
            if (row >= 0 && static_cast<size_t>(row) < level.view.size())
                result.push_back(static_cast<int>(level.view[static_cast<size_t>(row)]));
        }

        return result;
    }

    // Empties the box without triggering the live filter. Called when a list is
    // opened or left, so the text typed for one list never filters another.
    void clear_search_box(HWND dlg, tunein_browser_state& state)
    {
        state.ignoreBoxChange = true;
        SetDlgItemTextW(dlg, kIdTbSearch, L"");
        state.ignoreBoxChange = false;
        state.stack.back().filter.clear();
    }

    // Header click: sort the stations of this list by that column (again: reverse).
    // Categories (browse lines), titles and notes stay where they are; the selection
    // moves with its rows.
    void sort_by_column(HWND dlg, tunein_browser_state& state, int column)
    {
        tunein_level& level = state.stack.back();

        const auto isStation = [](const tunein_entry& e)
        {
            return e.kind == tunein_entry::kind_t::station;
        };

        if (column < 0 || column > 6 ||
            std::count_if(level.entries.begin(), level.entries.end(), isStation) < 2)
            return;

        const std::vector<int> selected = selected_indices(dlg, state);

        utag_sort_click(level.sort, column);
        const std::vector<size_t> order =
            utag_sort_rows(level.entries, level.sort, isStation,
                [&](const tunein_entry& x, const tunein_entry& y, int col)
                { return compare_entries(x, y, col, state.locations); });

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
        utag_listview_select(GetDlgItem(dlg, kIdTbList),
            utag_rows_of_entries(state.stack.back().view, moved));
    }

    // Loads `url` (modal progress window, abortable) and opens it as a new level.
    // Returns true when the new level was added.
    bool push_level(HWND dlg, tunein_browser_state& state,
        const std::string& fallbackTitle, const std::string& url, bool genres,
        bool fromSearchBox = false)
    {
        service_ptr_t<tunein_level_task> task =
            new service_impl_t<tunein_level_task>(url, genres);

        // flag_show_delayed: the progress window only appears if loading is slow.
        const bool completed = utag_run_modal(
            task,
            threaded_process::flag_show_abort | threaded_process::flag_show_delayed,
            dlg,
            "Loading from TuneIn...");

        if (!IsWindow(dlg))
            return false;

        if (!completed)
        {
            set_status(dlg, "Cancelled.");
            return false;
        }

        if (!task->error().empty())
        {
            set_status(dlg, "Could not load this list: " + task->error());
            return false;
        }

        tunein_level level;
        level.fromSearchBox = fromSearchBox;
        level.title = task->title().empty() ? fallbackTitle : task->title();
        level.entries = task->take_entries();

        if (level.entries.empty())
        {
            tunein_entry note;
            note.kind = tunein_entry::kind_t::note;
            note.label = "(no entries found)";
            level.entries.push_back(std::move(note));
        }

        state.stack.push_back(std::move(level));
        clear_search_box(dlg, state);
        refresh(dlg, state);
        set_status(dlg, std::to_string(state.stack.back().entries.size()) + " entries.");
        return true;
    }

    // ---- commands ---------------------------------------------------------------------------------

    // Asks for the TuneIn username and stores it. True if a name is now set.
    bool ask_username(HWND dlg, tunein_browser_state& state)
    {
        std::string user = saved_username();
        if (!prompt_text(dlg, L"TuneIn username",
            L"Your TuneIn username (used for My presets):", user))
            return false;

        user = ti_trim(user);
        g_cfg_tunein_username.set_string(user.c_str());

        // The home list shows the name: rebuild it.
        state.stack.front().entries = build_home_entries();
        if (state.stack.size() == 1)
            refresh(dlg, state);

        return !user.empty();
    }

    // ---- search box -----------------------------------------------------------------------

    std::string read_search_box(HWND dlg)
    {
        wchar_t buf[512] = {};
        GetDlgItemTextW(dlg, kIdTbSearch, buf, _countof(buf));

        try
        {
            return ti_trim(wide_to_utf8(buf));
        }
        catch (...)
        {
            return {};
        }
    }

    const wchar_t* search_hint(int mode)
    {
        switch (mode)
        {
        case mode_artist:    return L"Artist name, then press Enter";
        case mode_song:      return L"Song title, then press Enter";
        case mode_recommend: return L"Up to 10 artists separated by commas, then press Enter";
        default:             return L"Type to filter this list, or press Enter to search TuneIn";
        }
    }

    void update_search_hint(HWND dlg)
    {
        const LRESULT mode = SendDlgItemMessageW(dlg, kIdTbMode, CB_GETCURSEL, 0, 0);
        SendDlgItemMessageW(dlg, kIdTbSearch, EM_SETCUEBANNER, TRUE,
            reinterpret_cast<LPARAM>(search_hint(mode == CB_ERR ? mode_station : static_cast<int>(mode))));
    }

    // Selects the search type, then moves to the search box.
    void focus_search(HWND dlg, int mode)
    {
        SendDlgItemMessageW(dlg, kIdTbMode, CB_SETCURSEL, static_cast<WPARAM>(mode), 0);
        update_search_hint(dlg);
        SetFocus(GetDlgItem(dlg, kIdTbSearch));
        SendDlgItemMessageW(dlg, kIdTbSearch, EM_SETSEL, 0, -1);
        set_status(dlg, "Type in the search box and press Enter.");
    }

    // Live filter: with the "station" search type selected, the box narrows the
    // list being shown. The other search types are queries, so they never filter.
    // The home list has nothing to filter.
    void apply_filter(HWND dlg, tunein_browser_state& state)
    {
        if (state.stack.size() < 2)
            return;

        tunein_level& level = state.stack.back();
        const LRESULT sel = SendDlgItemMessageW(dlg, kIdTbMode, CB_GETCURSEL, 0, 0);
        const bool stationMode = sel == CB_ERR || static_cast<int>(sel) == mode_station;
        const std::string text = stationMode ? lowercase_ascii(read_search_box(dlg)) : std::string();
        if (text == level.filter)
            return;

        const std::vector<int> selected = selected_indices(dlg, state); // entry indexes
        level.filter = text;
        refresh(dlg, state);
        utag_listview_select(GetDlgItem(dlg, kIdTbList),
            utag_rows_of_entries(level.view, selected));

        if (text.empty())
            set_status(dlg, std::to_string(level.entries.size()) + " entries.");
        else
            set_status(dlg, std::to_string(level.view.size()) +
                " rows match. Press Enter to search TuneIn instead.");
    }

    // Runs the search typed in the box, using the selected search type.
    void run_search(HWND dlg, tunein_browser_state& state)
    {
        const std::string text = read_search_box(dlg);
        if (text.empty())
        {
            set_status(dlg, "Type in the search box and press Enter.");
            return;
        }

        const LRESULT sel = SendDlgItemMessageW(dlg, kIdTbMode, CB_GETCURSEL, 0, 0);
        const int mode = sel == CB_ERR ? mode_station : static_cast<int>(sel);

        std::string title;
        std::string url;

        if (mode == mode_recommend)
        {
            std::vector<std::string> artists;
            size_t start = 0;
            while (start <= text.size())
            {
                size_t comma = text.find(',', start);
                if (comma == std::string::npos)
                    comma = text.size();

                const std::string artist = ti_trim(text.substr(start, comma - start));
                if (!artist.empty())
                    artists.push_back(artist);

                start = comma + 1;
            }

            if (artists.empty())
                return;

            if (artists.size() > 10)
            {
                set_status(dlg, "You entered more than 10 artists.");
                return;
            }

            std::string query = "Recommend.ashx?partnerId=1";
            for (size_t i = 0; i < artists.size(); ++i)
                query += "&a[" + std::to_string(i) + "]=" + percent_encode(artists[i]);
            query += "&render=json";

            title = "Recommended stations";
            url = tunein_url(query);
        }
        else
        {
            const tunein_kind kind = mode == mode_artist ? tunein_kind::artist
                : mode == mode_song ? tunein_kind::song : tunein_kind::station;
            title = "Search: " + text;
            url = tunein_search_url(kind, text);
        }

        // A new search while a search result is showing replaces it, so Back
        // still returns to the list the search was started from.
        const bool wasSearch = state.stack.size() > 1 && state.stack.back().fromSearchBox;
        if (push_level(dlg, state, title, url, false, true) && wasSearch)
        {
            state.stack.erase(state.stack.end() - 2);
            refresh(dlg, state);
        }
    }

    void run_action(HWND dlg, tunein_browser_state& state, int action)
    {
        switch (action)
        {
        case act_genres:
            push_level(dlg, state, "Genres",
                tunein_url("Describe.ashx?c=genres&partnerId=1&render=json"), true);
            break;

        case act_presets:
        {
            if (saved_username().empty() && !ask_username(dlg, state))
                break;

            push_level(dlg, state, "My presets",
                tunein_url("Browse.ashx?c=presets&partnerId=1&username=" +
                    percent_encode(saved_username()) + "&render=json"),
                false);
            break;
        }

        case act_username:
            if (ask_username(dlg, state))
                set_status(dlg, "Username saved.");
            else
                set_status(dlg, "No username set.");
            break;

        // The search entries move to the search box (with the matching type)
        // instead of opening a popup.
        case act_search_station:
            focus_search(dlg, mode_station);
            break;
        case act_search_artist:
            focus_search(dlg, mode_artist);
            break;
        case act_search_song:
            focus_search(dlg, mode_song);
            break;

        case act_recommend:
            focus_search(dlg, mode_recommend);
            break;

        case act_station_recs:
        {
            const std::string id = playing_tunein_id();
            if (id.empty())
            {
                set_status(dlg, "The playing track has no TuneIn id "
                    "(play a station imported from TuneIn).");
                break;
            }

            push_level(dlg, state, "Recommendations",
                tunein_url("Browse.ashx?id=" + percent_encode(id) +
                    "&partnerId=1&render=json"),
                false);
            break;
        }

        default:
            break;
        }
    }

    // "Locations" button: looks up where the listed stations are (one request each)
    // and fills the Location column. Stations already looked up are skipped.
    void lookup_locations(HWND dlg, tunein_browser_state& state)
    {
        constexpr size_t kMaxLookups = 200;

        tunein_level& level = state.stack.back();
        std::vector<std::string> ids;

        for (const size_t i : level.view)
        {
            const tunein_entry& e = level.entries[i];
            if (e.kind != tunein_entry::kind_t::station || e.guideId.empty() ||
                state.locations.count(e.guideId) != 0)
                continue;

            if (std::find(ids.begin(), ids.end(), e.guideId) == ids.end())
                ids.push_back(e.guideId);
        }

        if (ids.empty())
        {
            set_status(dlg, "No stations to look up here (or they were already looked up).");
            return;
        }

        const bool capped = ids.size() > kMaxLookups;
        if (capped)
            ids.resize(kMaxLookups);

        service_ptr_t<tunein_location_task> task = new service_impl_t<tunein_location_task>(ids);

        utag_run_modal(
            task,
            threaded_process::flag_show_abort | threaded_process::flag_show_progress,
            dlg,
            "Looking up station locations...");

        if (!IsWindow(dlg))
            return;

        for (auto& kv : task->take_result())
            state.locations[kv.first] = std::move(kv.second);

        const std::vector<int> selected = selected_indices(dlg, state);
        refresh(dlg, state);
        utag_listview_select(GetDlgItem(dlg, kIdTbList),
            utag_rows_of_entries(state.stack.back().view, selected));

        set_status(dlg, capped
            ? "Looked up the first 200 stations; filter the list or press Locations again for more."
            : "Locations added.");
    }

    void import_selected(HWND dlg, tunein_browser_state& state)
    {
        const tunein_level& level = state.stack.back();

        std::vector<tunein_candidate> candidates;
        std::set<std::string> seen;

        for (const int index : selected_indices(dlg, state))
        {
            if (index < 0 || static_cast<size_t>(index) >= level.entries.size())
                continue;

            const tunein_entry& e = level.entries[static_cast<size_t>(index)];
            if (e.kind != tunein_entry::kind_t::station)
                continue;

            if (!seen.insert(e.guideId.empty() ? e.url : e.guideId).second)
                continue;

            candidates.push_back({ e.name, e.url, e.image, e.guideId });
        }

        if (candidates.empty())
        {
            set_status(dlg, "Select one or more stations first (entries starting with > are lists).");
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
            ? "TuneIn - " + level.title
            : std::string("TuneIn");

        const size_t count = candidates.size();
        tunein_start_import(description, std::move(candidates), parentFolder);
        set_status(dlg, "Importing " + std::to_string(count) + " station(s)...");
    }

    void open_selected(HWND dlg, tunein_browser_state& state)
    {
        const std::vector<int> selected = selected_indices(dlg, state);
        const tunein_level& level = state.stack.back();

        if (selected.empty() || selected[0] < 0 ||
            static_cast<size_t>(selected[0]) >= level.entries.size())
        {
            set_status(dlg, "Select an entry first.");
            return;
        }

        // Copy: pushing a level may reallocate the stack.
        const tunein_entry entry = level.entries[static_cast<size_t>(selected[0])];

        switch (entry.kind)
        {
        case tunein_entry::kind_t::link:
            push_level(dlg, state, entry.name, entry.url, false);
            break;

        case tunein_entry::kind_t::action:
            run_action(dlg, state, entry.action);
            break;

        case tunein_entry::kind_t::station:
            import_selected(dlg, state);
            break;

        default:
            set_status(dlg, "Nothing to open here.");
            break;
        }
    }

    // ---- window ----------------------------------------------------------------------------------------

    INT_PTR CALLBACK tunein_browser_proc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
    {
        auto* state = reinterpret_cast<tunein_browser_state*>(
            GetWindowLongPtrW(dlg, DWLP_USER));

        switch (msg)
        {
        case WM_INITDIALOG:
        {
            state = reinterpret_cast<tunein_browser_state*>(lp);
            SetWindowLongPtrW(dlg, DWLP_USER, lp);

            state->darkHooks.AddDialogWithControls(dlg);
            {
                // The result table: columns like the All tab, in the UI's colors and font.
                static const utag_lv_column columns[] = {
                    { L"Name", 170, false }, { L"Type", 44, false }, { L"Format", 40, false },
                    { L"Bitrate", 46, true }, { L"Reliability", 50, true },
                    { L"Location", 90, false }, { L"Now playing", 130, false }
                };
                utag_listview_create(dlg, kIdTbList, 8, 24, 504, 166, columns, _countof(columns),
                    utag_pane_columns_load(dlg, utag_pane_columns::tunein));
            }

            tunein_level home;
            home.title = "TuneIn";
            home.entries = build_home_entries();
            state->stack.push_back(std::move(home));

            refresh(dlg, *state);
            set_status(dlg, "Open a category, or search. Select stations and press Import selected.");
            for (const wchar_t* item : { L"Station", L"Artist", L"Song title", L"Recommend" })
                SendDlgItemMessageW(dlg, kIdTbMode, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(item));
            SendDlgItemMessageW(dlg, kIdTbMode, CB_SETCURSEL, mode_station, 0);
            update_search_hint(dlg);
            SetFocus(GetDlgItem(dlg, kIdTbList));
            return FALSE; // focus set manually
        }

        case WM_COMMAND:
        {
            if (state == nullptr)
                break;

            const int id = LOWORD(wp);
            const int code = HIWORD(wp);

            if (id == kIdTbMode)
            {
                if (code == CBN_SELCHANGE)
                {
                    update_search_hint(dlg);
                    apply_filter(dlg, *state); // only the station type filters
                }
                return TRUE;
            }

            if (id == kIdTbSearch)
            {
                // Typing narrows the list; the TuneIn search still runs on Enter.
                if (code == EN_CHANGE && !state->ignoreBoxChange)
                    apply_filter(dlg, *state);
                return TRUE;
            }

            {
                const bool inSearch = GetFocus() == GetDlgItem(dlg, kIdTbSearch);
                if (id == IDCANCEL && inSearch && !read_search_box(dlg).empty())
                {
                    SetDlgItemTextW(dlg, kIdTbSearch, L""); // Esc clears the box first
                    return TRUE;
                }
                if (id == IDOK && inSearch)
                {
                    run_search(dlg, *state);
                    return TRUE;
                }
            }

            if (id == IDCANCEL)
            {
                utag_search_window_close(dlg);
                return TRUE;
            }

            if (id == IDOK || (id == kIdTbList && code == LBN_DBLCLK))
            {
                open_selected(dlg, *state);
                return TRUE;
            }

            if (id == kIdTbBack && state->stack.size() > 1)
            {
                state->stack.pop_back();
                clear_search_box(dlg, *state);
                refresh(dlg, *state);
                set_status(dlg, "");
                return TRUE;
            }

            if (id == kIdTbHome && state->stack.size() > 1)
            {
                state->stack.resize(1);
                clear_search_box(dlg, *state);
                refresh(dlg, *state);
                set_status(dlg, "");
                return TRUE;
            }

            if (id == kIdTbImport)
            {
                import_selected(dlg, *state);
                return TRUE;
            }

            if (id == kIdTbLocations)
            {
                lookup_locations(dlg, *state);
                return TRUE;
            }

            break;
        }

        case WM_NOTIFY:
        {
            // Double-click on a row: the same as Open / Import selected.
            const NMHDR* notification = reinterpret_cast<const NMHDR*>(lp);
            if (notification != nullptr && notification->idFrom == kIdTbList &&
                notification->code == NM_DBLCLK)
            {
                SendMessageW(dlg, WM_COMMAND, MAKEWPARAM(IDOK, 0), 0);
                return TRUE;
            }
            if (notification != nullptr && state != nullptr &&
                notification->idFrom == kIdTbList && notification->code == LVN_COLUMNCLICK)
            {
                sort_by_column(dlg, *state, reinterpret_cast<const NMLISTVIEW*>(lp)->iSubItem);
                return TRUE;
            }
            break;
        }

        case WM_DESTROY:
        {
            const std::string widths = utag_listview_widths_text(GetDlgItem(dlg, kIdTbList));
            if (!widths.empty())
                utag_pane_columns_save(dlg, utag_pane_columns::tunein, widths.c_str());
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

    // Creates the TuneIn pane: a child dialog of the unified Search window.
    HWND create_tunein_pane(HWND parent)
    {
        constexpr WORD kButton = 0x0080, kEdit = 0x0081, kStatic = 0x0082, kListBox = 0x0083, kComboBox = 0x0085;

        dialog_template t;
        t.begin(WS_CHILD | DS_CONTROL,
            0, 0, kUtagPaneWidth, kUtagPaneHeight, L"", L"Segoe UI", 8);

        t.item(kComboBox, CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP,
            8, 7, 62, 60, kIdTbMode, L"");
        t.item(kEdit, ES_AUTOHSCROLL | WS_BORDER | WS_TABSTOP,
            74, 7, 438, 13, kIdTbSearch, L"");
        t.item(kStatic, SS_LEFT | SS_ENDELLIPSIS, 8, 194, 504, 10, kIdTbStatus, L"");

        t.item(kButton, BS_PUSHBUTTON | WS_TABSTOP, 8, 212, 40, 14, kIdTbHome, L"Home");
        t.item(kButton, BS_PUSHBUTTON | WS_TABSTOP, 52, 212, 40, 14, kIdTbBack, L"< Back");
        t.item(kButton, BS_PUSHBUTTON | WS_TABSTOP, 96, 212, 40, 14, IDOK, L"Open");
        t.item(kButton, BS_PUSHBUTTON | WS_TABSTOP, 140, 212, 80, 14, kIdTbImport, L"Import selected");
        t.item(kButton, BS_PUSHBUTTON | WS_TABSTOP, 224, 212, 60, 14, kIdTbLocations, L"Locations");

        auto* state = new tunein_browser_state;
        const HWND dlg = CreateDialogIndirectParamW(
            core_api::get_my_instance(), t.data(), parent,
            tunein_browser_proc, reinterpret_cast<LPARAM>(state));

        if (dlg == nullptr)
        {
            delete state;
            return nullptr;
        }

        return dlg;
    }
}

HWND utag_create_tunein_pane(HWND parent)
{
    return create_tunein_pane(parent);
}

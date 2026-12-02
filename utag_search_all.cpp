
#include "utag_radio.h"
#include "utag_tunein.h"

#include <algorithm>
#include <commctrl.h>
#include <iterator>
#include <set>
#include <vector>
#include <uxtheme.h>

#pragma comment(lib, "Comctl32.lib")
#pragma comment(lib, "UxTheme.lib")

// -----------------------------------------------------------------------------
// File > Utag Input > Search all directories...
//
// One search box for every directory: Radio Browser, TuneIn, the Icecast
// directory and RCAST are searched together and the stations found are shown in a single
// list. Select the ones you want and press "Import selected"; each station is
// imported by the same code the individual browse windows use (same default
// folder, same logo handling); the new files all go to one "Search all" playlist.
// -----------------------------------------------------------------------------

namespace
{
    constexpr int kIdAllSearch = 1601;
    constexpr int kIdAllRadio = 1602;
    constexpr int kIdAllTunein = 1603;
    constexpr int kIdAllIcecast = 1604;
    constexpr int kIdAllList = 1605;
    constexpr int kIdAllStatus = 1606;
    constexpr int kIdAllSelectAll = 1607;
    constexpr int kIdAllImport = 1608;
    constexpr int kIdAllRcast = 1609;

    // Keep the combined result table bounded for responsive rendering.
    constexpr size_t kAllListMax = 32767;

    enum class source_t
    {
        radio_browser,
        tunein,
        icecast,
        rcast
    };

    struct result_row
    {
        source_t source = source_t::radio_browser;
        std::string name;
        std::string label;
        std::string streamKey;
        std::string format;
        std::string country;
        std::string url;
        json station;
        tunein_candidate candidate;
    };

    struct all_state
    {
        fb2k::CCoreDarkModeHooks darkHooks;
        std::vector<result_row> rows;
        std::string query;
    };

    HWND g_allWnd = nullptr;

    // ---- helpers ------------------------------------------------------------------------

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

    void set_status(HWND dlg, const std::string& text)
    {
        SetDlgItemTextW(dlg, kIdAllStatus, to_wide_safe(text).c_str());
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

    std::string json_text(const json& object, const char* key)
    {
        const auto it = object.find(key);
        if (it == object.end() || !it->is_string())
            return {};
        return trim_ascii(it->get<std::string>());
    }

    bool is_http_url(const std::string& url)
    {
        return url.rfind("http://", 0) == 0 || url.rfind("https://", 0) == 0;
    }

    std::string stream_key(const std::string& url)
    {
        std::string key = lowercase_ascii(url);
        while (!key.empty() && key.back() == '/')
            key.pop_back();
        return key;
    }

    const char* source_tag(source_t source)
    {
        switch (source)
        {
        case source_t::radio_browser: return "Radio Browser";
        case source_t::tunein:        return "TuneIn";
        case source_t::icecast:       return "Icecast";
        default:                      return "RCAST";
        }
    }

    std::string make_label(source_t source, const std::string& name,
        const std::string& info, const std::string& country)
    {
        std::string label = std::string("[") + source_tag(source) + "]  " + name;
        if (!info.empty())
            label += "  [" + info + "]";
        if (!country.empty())
            label += "  " + country;
        return label;
    }

    std::string codec_info(const std::string& codec, const json& bitrate)
    {
        std::string info = codec;

        if (bitrate.is_number() && bitrate.get<double>() > 0)
        {
            if (!info.empty())
                info += " ";
            info += std::to_string(static_cast<long long>(bitrate.get<double>())) + " kbps";
        }

        return info;
    }

    // ---- dark-mode helpers (same method as Station Logo) -------------------------------

    bool dialog_is_dark(HWND dlg)
    {
        const HWND status = GetDlgItem(dlg, kIdAllStatus);
        if (status == nullptr)
            return false;

        const HDC dc = GetDC(dlg);
        if (dc == nullptr)
            return false;

        SendMessageW(dlg, WM_CTLCOLORSTATIC,
            reinterpret_cast<WPARAM>(dc),
            reinterpret_cast<LPARAM>(status));

        const COLORREF text = GetTextColor(dc);
        ReleaseDC(dlg, dc);

        const int luminance =
            (GetRValue(text) * 299 +
                GetGValue(text) * 587 +
                GetBValue(text) * 114) / 1000;

        return luminance > 128;
    }

    LRESULT CALLBACK dark_header_subclass(
        HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,
        UINT_PTR id, DWORD_PTR data)
    {
        if (msg == WM_NOTIFY)
        {
            const NMHDR* notification =
                reinterpret_cast<const NMHDR*>(lp);

            if (notification != nullptr &&
                notification->code == NM_CUSTOMDRAW)
            {
                auto* draw =
                    reinterpret_cast<NMCUSTOMDRAW*>(lp);

                switch (draw->dwDrawStage)
                {
                case CDDS_PREPAINT:
                    return CDRF_NOTIFYITEMDRAW;

                case CDDS_ITEMPREPAINT:
                {
                    const bool selected =
                        (draw->uItemState & CDIS_SELECTED) != 0;

                    const COLORREF background =
                        selected ? RGB(64, 64, 64) : RGB(45, 45, 45);

                    const COLORREF textColor = RGB(228, 228, 228);
                    const COLORREF divider = RGB(80, 80, 80);

                    HDC dc = draw->hdc;
                    RECT rect = draw->rc;

                    HBRUSH brush = CreateSolidBrush(background);
                    FillRect(dc, &rect, brush);
                    DeleteObject(brush);

                    SetBkMode(dc, TRANSPARENT);
                    SetTextColor(dc, textColor);

                    wchar_t text[256] = {};

                    HDITEMW headerItem = {};
                    headerItem.mask = HDI_TEXT;
                    headerItem.pszText = text;
                    headerItem.cchTextMax = _countof(text);

                    Header_GetItem(
                        notification->hwndFrom,
                        static_cast<int>(draw->dwItemSpec),
                        &headerItem);

                    HFONT font = reinterpret_cast<HFONT>(
                        SendMessageW(notification->hwndFrom,
                            WM_GETFONT, 0, 0));

                    if (font != nullptr)
                    {
                        const HGDIOBJ oldFont = SelectObject(dc, font);

                        RECT textRect = rect;
                        textRect.left += 6;
                        textRect.right -= 4;

                        DrawTextW(dc, text, -1, &textRect,
                            DT_LEFT | DT_VCENTER | DT_SINGLELINE |
                            DT_END_ELLIPSIS);

                        SelectObject(dc, oldFont);
                    }
                    else
                    {
                        RECT textRect = rect;
                        textRect.left += 6;
                        textRect.right -= 4;

                        DrawTextW(dc, text, -1, &textRect,
                            DT_LEFT | DT_VCENTER | DT_SINGLELINE |
                            DT_END_ELLIPSIS);
                    }

                    HPEN pen = CreatePen(PS_SOLID, 1, divider);
                    const HGDIOBJ oldPen = SelectObject(dc, pen);

                    MoveToEx(dc, rect.right - 1, rect.top, nullptr);
                    LineTo(dc, rect.right - 1, rect.bottom);

                    SelectObject(dc, oldPen);
                    DeleteObject(pen);

                    return CDRF_SKIPDEFAULT;
                }
                }
            }
        }

        if (msg == WM_NCDESTROY)
            RemoveWindowSubclass(hwnd, dark_header_subclass, id);

        return DefSubclassProc(hwnd, msg, wp, lp);
    }

    void apply_list_theme(HWND list, bool dark)
    {
        if (list == nullptr)
            return;

        const HWND header = ListView_GetHeader(list);

        if (dark)
        {
            SetWindowTheme(list, L"DarkMode_Explorer", nullptr);

            if (header != nullptr)
            {
                SetWindowTheme(header, L"DarkMode_ItemsView", nullptr);
                SetWindowSubclass(list, dark_header_subclass, 1, 0);
            }

            const COLORREF background = RGB(32, 32, 32);

            ListView_SetBkColor(list, background);
            ListView_SetTextBkColor(list, background);
            ListView_SetTextColor(list, RGB(228, 228, 228));
        }
        else
        {
            SetWindowTheme(list, L"Explorer", nullptr);

            if (header != nullptr)
                SetWindowTheme(header, L"Explorer", nullptr);

            ListView_SetBkColor(list, GetSysColor(COLOR_WINDOW));
            ListView_SetTextBkColor(list, GetSysColor(COLOR_WINDOW));
            ListView_SetTextColor(list, GetSysColor(COLOR_WINDOWTEXT));
        }

        InvalidateRect(list, nullptr, TRUE);

        if (header != nullptr)
            InvalidateRect(header, nullptr, TRUE);
    }

    // ---- searching Radio Browser and TuneIn (worker thread) -------------------------------

    class all_search_task : public threaded_process_callback
    {
    public:
        all_search_task(std::string query, bool radio, bool tunein, bool rcast)
            : m_query(std::move(query)), m_radio(radio), m_tunein(tunein), m_rcast(rcast)
        {
        }

        void run(threaded_process_status& status, abort_callback& abort) override
        {
            if (m_radio)
            {
                status.set_item("Searching Radio Browser...");
                guarded("Radio Browser", [&] { search_radio_browser(abort); });
            }

            if (m_tunein)
            {
                status.set_item("Searching TuneIn...");
                guarded("TuneIn", [&] { search_tunein(abort); });
            }

            if (m_rcast)
            {
                status.set_item("Searching RCAST...");
                guarded("RCAST", [&] { search_rcast(abort, status); });
            }
        }

        void on_done(HWND, bool) override {}

        std::vector<result_row> take_rows() { return std::move(m_rows); }
        const std::vector<std::string>& errors() const { return m_errors; }

    private:
        template <typename F>
        void guarded(const char* service, F&& body)
        {
            try
            {
                body();
            }
            catch (const exception_aborted&)
            {
                throw;
            }
            catch (const std::exception& e)
            {
                m_errors.push_back(std::string(service) + ": " + e.what());
            }
            catch (...)
            {
                m_errors.push_back(std::string(service) + ": unexpected error");
            }
        }

        void search_radio_browser(abort_callback& abort)
        {
            const std::string path =
                "/json/stations/search?hidebroken=true&order=clickcount&reverse=true&limit=100000&name=" +
                percent_encode(m_query);

            std::string body;
            std::string error;

            if (!radio_fetch(path, abort, body, error))
            {
                m_errors.push_back("Radio Browser: " +
                    (error.empty() ? std::string("request failed") : error));
                return;
            }

            const json response = json::parse(body, nullptr, false);

            if (response.is_discarded() || !response.is_array())
            {
                m_errors.push_back("Radio Browser: unexpected response");
                return;
            }

            for (const json& station : response)
            {
                if (!station.is_object())
                    continue;

                const std::string name = json_text(station, "name");
                std::string url = json_text(station, "url_resolved");

                if (url.empty())
                    url = json_text(station, "url");

                if (name.empty() || !is_http_url(url))
                    continue;

                const auto bitrate = station.find("bitrate");

                result_row row;
                row.source = source_t::radio_browser;
                row.name = name;
                row.streamKey = stream_key(url);
                row.format = codec_info(json_text(station, "codec"),
                    bitrate == station.end() ? json() : *bitrate);
                row.country = json_text(station, "country");

                if (row.country.empty())
                    row.country = json_text(station, "countrycode");

                row.url = url;
                row.label = make_label(row.source, name, row.format, row.country);
                row.station = station;

                m_rows.push_back(std::move(row));
            }
        }

        void search_tunein(abort_callback& abort)
        {
            json response;
            std::string error;

            if (!tunein_fetch_json(
                tunein_search_url(tunein_kind::station, m_query),
                abort, response, error))
            {
                m_errors.push_back("TuneIn: " +
                    (error.empty() ? std::string("request failed") : error));
                return;
            }

            const auto body = response.find("body");

            if (body == response.end() || !body->is_array())
            {
                m_errors.push_back("TuneIn: unexpected response");
                return;
            }

            std::vector<tunein_entry> entries;
            tunein_parse_entries(*body, entries);

            std::set<std::string> seen;

            for (const tunein_entry& e : entries)
            {
                if (e.kind != tunein_entry::kind_t::station || e.name.empty())
                    continue;

                if (!seen.insert(e.guideId.empty() ? e.url : e.guideId).second)
                    continue;

                result_row row;
                row.source = source_t::tunein;
                row.name = e.name;
                row.url = e.url;
                row.label = make_label(row.source, e.name, {}, {});
                row.candidate = { e.name, e.url, e.image, e.guideId };

                m_rows.push_back(std::move(row));
            }
        }

        void search_rcast(abort_callback& abort, threaded_process_status& status)
        {
            std::vector<rcast_hit> hits;
            std::string error;

            if (!rcast_search_directory(m_query, abort, &status, hits, error))
            {
                m_errors.push_back("RCAST: " +
                    (error.empty() ? std::string("request failed") : error));
                return;
            }

            for (rcast_hit& hit : hits)
            {
                if (hit.name.empty())
                    continue;

                result_row row;
                row.source = source_t::rcast;
                row.name = hit.name;
                row.url = json_text(hit.station, "url");
                row.streamKey = stream_key(row.url);
                row.country = json_text(hit.station, "country");
                row.label = make_label(row.source, hit.name, {}, row.country);
                row.station = std::move(hit.station);

                m_rows.push_back(std::move(row));
            }
        }

        std::string m_query;
        bool m_radio;
        bool m_tunein;
        bool m_rcast;
        std::vector<result_row> m_rows;
        std::vector<std::string> m_errors;
    };

    // ---- window helpers ---------------------------------------------------------------------

    std::string read_search_box(HWND dlg)
    {
        wchar_t buf[512] = {};
        GetDlgItemTextW(dlg, kIdAllSearch, buf, _countof(buf));

        try
        {
            return trim_ascii(wide_to_utf8(buf));
        }
        catch (...)
        {
            return {};
        }
    }

    bool is_checked(HWND dlg, int id)
    {
        return IsDlgButtonChecked(dlg, id) == BST_CHECKED;
    }

    std::vector<int> selected_indices(HWND dlg)
    {
        const HWND list = GetDlgItem(dlg, kIdAllList);
        std::vector<int> result;

        if (list == nullptr)
            return result;

        int index = -1;

        while ((index = ListView_GetNextItem(list, index, LVNI_SELECTED)) != -1)
            result.push_back(index);

        return result;
    }

    void render(HWND dlg, const all_state& state)
    {
        const HWND list = GetDlgItem(dlg, kIdAllList);

        if (list == nullptr)
            return;

        SendMessageW(list, WM_SETREDRAW, FALSE, 0);
        ListView_DeleteAllItems(list);

        for (const result_row& row : state.rows)
        {
            const std::wstring source = to_wide_safe(source_tag(row.source));
            const std::wstring name = to_wide_safe(row.name);
            const std::wstring format = to_wide_safe(row.format);
            const std::wstring country = to_wide_safe(row.country);
            const std::wstring url = to_wide_safe(row.url);

            LVITEMW item = {};
            item.mask = LVIF_TEXT;
            item.iItem = ListView_GetItemCount(list);
            item.iSubItem = 0;
            item.pszText = const_cast<wchar_t*>(source.c_str());

            const int index = ListView_InsertItem(list, &item);

            if (index >= 0)
            {
                ListView_SetItemText(list, index, 1, const_cast<wchar_t*>(name.c_str()));
                ListView_SetItemText(list, index, 2, const_cast<wchar_t*>(format.c_str()));
                ListView_SetItemText(list, index, 3, const_cast<wchar_t*>(country.c_str()));
                ListView_SetItemText(list, index, 4, const_cast<wchar_t*>(url.c_str()));
            }
        }

        SendMessageW(list, WM_SETREDRAW, TRUE, 0);
        InvalidateRect(list, nullptr, TRUE);
    }

    void create_results_table(HWND dlg)
    {
        INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_LISTVIEW_CLASSES };
        InitCommonControlsEx(&icc);

        RECT bounds = { 8, 40, 512, 190 };
        MapDialogRect(dlg, &bounds);

        const HWND list = CreateWindowExW(
            WS_EX_CLIENTEDGE,
            WC_LISTVIEWW,
            L"",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP |
            LVS_REPORT | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER,
            bounds.left,
            bounds.top,
            bounds.right - bounds.left,
            bounds.bottom - bounds.top,
            dlg,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdAllList)),
            core_api::get_my_instance(),
            nullptr);

        if (list == nullptr)
            return;

        SendMessageW(list, WM_SETFONT,
            SendMessageW(dlg, WM_GETFONT, 0, 0), TRUE);

        ListView_SetExtendedListViewStyle(
            list,
            LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_LABELTIP);

        const wchar_t* names[] = {
            L"Directory",
            L"Station",
            L"Format",
            L"Country",
            L"Stream / Guide URL"
        };

        const int widths[] = { 82, 130, 65, 75, 152 };

        for (int i = 0; i < 5; ++i)
        {
            RECT columnBounds = { 0, 0, widths[i], 0 };
            MapDialogRect(dlg, &columnBounds);

            LVCOLUMNW column = {};
            column.mask = LVCF_TEXT | LVCF_WIDTH;
            column.pszText = const_cast<wchar_t*>(names[i]);
            column.cx = columnBounds.right;

            ListView_InsertColumn(list, i, &column);
        }

        // Apply the theme only after the ListView and header exist.
        apply_list_theme(list, dialog_is_dark(dlg));
    }

    // ---- search ---------------------------------------------------------------------------

    void run_search(HWND dlg, all_state& state)
    {
        const std::string query = read_search_box(dlg);

        if (query.empty())
        {
            set_status(dlg, "Type a station name, genre or keyword and press Enter.");
            return;
        }

        const bool useRadio = is_checked(dlg, kIdAllRadio);
        const bool useTunein = is_checked(dlg, kIdAllTunein);
        const bool useIcecast = is_checked(dlg, kIdAllIcecast);
        const bool useRcast = is_checked(dlg, kIdAllRcast);

        if (!useRadio && !useTunein && !useIcecast && !useRcast)
        {
            set_status(dlg, "Tick at least one directory to search.");
            return;
        }

        std::vector<result_row> rows;
        std::vector<std::string> errors;

        if (useIcecast)
        {
            std::vector<icecast_hit> hits;
            std::string error;
            const bool ok = icecast_search_directory(dlg, query, hits, error);

            if (!IsWindow(dlg))
                return;

            if (!ok && error.empty())
            {
                set_status(dlg, "Cancelled.");
                return;
            }

            if (!ok)
            {
                errors.push_back("Icecast: " + error);
            }
            else
            {
                for (icecast_hit& hit : hits)
                {
                    std::string url = json_text(hit.station, "url_resolved");

                    if (url.empty())
                        url = json_text(hit.station, "url");

                    const auto bitrate = hit.station.find("bitrate");

                    result_row row;
                    row.source = source_t::icecast;
                    row.name = hit.name;
                    row.streamKey = stream_key(url);
                    row.format = codec_info(hit.codec,
                        bitrate == hit.station.end() ? json() : *bitrate);
                    row.url = url;
                    row.label = make_label(row.source, hit.name, row.format, {});
                    row.station = std::move(hit.station);

                    rows.push_back(std::move(row));
                }
            }
        }

        if (useRadio || useTunein || useRcast)
        {
            service_ptr_t<all_search_task> task =
                new service_impl_t<all_search_task>(
                    query, useRadio, useTunein, useRcast);

            const bool completed = threaded_process::g_run_modal(
                task,
                threaded_process::flag_show_abort |
                threaded_process::flag_show_delayed,
                dlg,
                "Searching directories...");

            if (!IsWindow(dlg))
                return;

            if (!completed)
            {
                set_status(dlg, "Cancelled.");
                return;
            }

            std::vector<result_row> found = task->take_rows();

            rows.insert(rows.end(),
                std::make_move_iterator(found.begin()),
                std::make_move_iterator(found.end()));

            for (const std::string& e : task->errors())
                errors.push_back(e);
        }

        // De-duplicate streams, preferring Radio Browser where possible.
        {
            std::stable_sort(rows.begin(), rows.end(),
                [](const result_row& a, const result_row& b)
                {
                    return static_cast<int>(a.source) <
                        static_cast<int>(b.source);
                });

            std::set<std::string> seen;
            std::vector<result_row> unique;
            unique.reserve(rows.size());

            for (result_row& row : rows)
            {
                if (!row.streamKey.empty() &&
                    !seen.insert(row.streamKey).second)
                    continue;

                unique.push_back(std::move(row));
            }

            rows = std::move(unique);
        }

        std::stable_sort(rows.begin(), rows.end(),
            [](const result_row& a, const result_row& b)
            {
                return compare_names(a.name, b.name) < 0;
            });

        if (rows.size() > kAllListMax)
            rows.resize(kAllListMax);

        size_t counts[4] = { 0, 0, 0, 0 };

        for (const result_row& row : rows)
            ++counts[static_cast<int>(row.source)];

        state.rows = std::move(rows);
        state.query = query;

        render(dlg, state);

        std::string status =
            std::to_string(state.rows.size()) + " stations";

        if (!state.rows.empty())
        {
            status += " (Radio Browser " + std::to_string(counts[0]) +
                ", TuneIn " + std::to_string(counts[1]) +
                ", Icecast " + std::to_string(counts[2]) +
                ", RCAST " + std::to_string(counts[3]) + ")";
        }

        status += ".";

        for (const std::string& e : errors)
            status += " " + e + ".";

        set_status(dlg, status);

        if (!state.rows.empty())
            SetFocus(GetDlgItem(dlg, kIdAllList));
    }

    // ---- importing -----------------------------------------------------------------------

    void import_selected(HWND dlg, all_state& state)
    {
        std::vector<json> radioStations;
        std::vector<json> icecastStations;
        std::vector<json> rcastStations;
        std::vector<tunein_candidate> tuneinStations;

        for (const int index : selected_indices(dlg))
        {
            if (index < 0 ||
                static_cast<size_t>(index) >= state.rows.size())
                continue;

            const result_row& row =
                state.rows[static_cast<size_t>(index)];

            switch (row.source)
            {
            case source_t::radio_browser:
                radioStations.push_back(row.station);
                break;

            case source_t::icecast:
                icecastStations.push_back(row.station);
                break;

            case source_t::tunein:
                tuneinStations.push_back(row.candidate);
                break;

            case source_t::rcast:
                rcastStations.push_back(row.station);
                break;
            }
        }

        const size_t count =
            radioStations.size() +
            icecastStations.size() +
            tuneinStations.size() +
            rcastStations.size();

        if (count == 0)
        {
            set_status(dlg, "Select one or more stations first.");
            return;
        }

        std::wstring parentFolder;

        EnableWindow(dlg, FALSE);
        const bool haveFolder = get_default_folder(parentFolder, false);
        EnableWindow(dlg, TRUE);

        if (!haveFolder)
            return;

        const std::string suffix = " - Search: " + state.query;

        if (!radioStations.empty())
        {
            radio_start_import_stations(
                "Radio Browser",
                "Radio Browser" + suffix,
                std::move(radioStations),
                parentFolder,
                true,
                true);
        }

        if (!icecastStations.empty())
        {
            radio_start_import_stations(
                "Icecast Directory",
                "Icecast Directory" + suffix,
                std::move(icecastStations),
                parentFolder,
                true,
                true);
        }

        if (!tuneinStations.empty())
        {
            tunein_start_import(
                "TuneIn" + suffix,
                std::move(tuneinStations),
                parentFolder,
                true);
        }

        if (!rcastStations.empty())
        {
            if (!rcast_import_stations(
                dlg,
                std::move(rcastStations),
                parentFolder,
                "RCAST Directory" + suffix,
                true))
            {
                set_status(dlg, "Cancelled.");
                return;
            }
        }

        set_status(dlg,
            "Importing " + std::to_string(count) + " station(s)...");
    }

    // ---- window ----------------------------------------------------------------------------

    INT_PTR CALLBACK search_all_proc(
        HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
    {
        auto* state = reinterpret_cast<all_state*>(
            GetWindowLongPtrW(dlg, DWLP_USER));

        switch (msg)
        {
        case WM_INITDIALOG:
        {
            state = reinterpret_cast<all_state*>(lp);
            SetWindowLongPtrW(dlg, DWLP_USER, lp);

            modeless_dialog_manager::g_add(dlg);

            // Apply dark-mode hooks to existing dialog controls first.
            state->darkHooks.AddDialogWithControls(dlg);

            // Create the ListView after the hooks have been applied.
            create_results_table(dlg);

            CheckDlgButton(dlg, kIdAllRadio, BST_CHECKED);
            CheckDlgButton(dlg, kIdAllTunein, BST_CHECKED);
            CheckDlgButton(dlg, kIdAllIcecast, BST_CHECKED);
            CheckDlgButton(dlg, kIdAllRcast, BST_CHECKED);

            SendDlgItemMessageW(
                dlg,
                kIdAllSearch,
                EM_SETCUEBANNER,
                TRUE,
                reinterpret_cast<LPARAM>(
                    L"Station name, genre or keyword, then press Enter"));

            set_status(
                dlg,
                "Search every ticked directory at once, then select stations and press Import selected.");

            SetFocus(GetDlgItem(dlg, kIdAllSearch));
            return FALSE;
        }

        case WM_COMMAND:
        {
            if (state == nullptr)
                break;

            const int id = LOWORD(wp);

            if (id == kIdAllSearch)
                return TRUE;

            {
                const bool inSearch =
                    GetFocus() == GetDlgItem(dlg, kIdAllSearch);

                if (id == IDCANCEL && inSearch &&
                    !read_search_box(dlg).empty())
                {
                    SetDlgItemTextW(dlg, kIdAllSearch, L"");
                    return TRUE;
                }
            }

            if (id == IDCANCEL)
            {
                DestroyWindow(dlg);
                return TRUE;
            }

            if (id == IDOK)
            {
                if (GetFocus() == GetDlgItem(dlg, kIdAllList))
                    import_selected(dlg, *state);
                else
                    run_search(dlg, *state);

                return TRUE;
            }

            if (id == kIdAllSelectAll)
            {
                ListView_SetItemState(
                    GetDlgItem(dlg, kIdAllList),
                    -1,
                    LVIS_SELECTED,
                    LVIS_SELECTED);

                SetFocus(GetDlgItem(dlg, kIdAllList));
                return TRUE;
            }

            if (id == kIdAllImport)
            {
                import_selected(dlg, *state);
                return TRUE;
            }

            break;
        }

        case WM_NOTIFY:
            if (state != nullptr)
            {
                const NMHDR* header =
                    reinterpret_cast<const NMHDR*>(lp);

                if (header != nullptr &&
                    header->idFrom == kIdAllList &&
                    header->code == NM_DBLCLK)
                {
                    import_selected(dlg, *state);
                    return TRUE;
                }
            }
            break;

        case WM_CLOSE:
            DestroyWindow(dlg);
            return TRUE;

        case WM_NCDESTROY:
            modeless_dialog_manager::g_remove(dlg);
            SetWindowLongPtrW(dlg, DWLP_USER, 0);

            if (g_allWnd == dlg)
                g_allWnd = nullptr;

            delete state;
            break;

        default:
            break;
        }

        return FALSE;
    }

    // Opens the modeless window, or brings the open one to the front.
    void open_search_all(HWND owner)
    {
        if (g_allWnd != nullptr && IsWindow(g_allWnd))
        {
            ShowWindow(g_allWnd, SW_RESTORE);
            SetForegroundWindow(g_allWnd);
            return;
        }

        constexpr WORD kButton = 0x0080;
        constexpr WORD kEdit = 0x0081;
        constexpr WORD kStatic = 0x0082;

        dialog_template t;

        t.begin(
            WS_POPUP | WS_CAPTION | WS_SYSMENU |
            DS_MODALFRAME | DS_CENTER,
            0, 0, 520, 232,
            L"Search all directories",
            L"Segoe UI",
            8);

        t.item(
            kEdit,
            ES_AUTOHSCROLL | WS_BORDER | WS_TABSTOP,
            8, 7, 424, 13,
            kIdAllSearch,
            L"");

        t.item(
            kButton,
            BS_DEFPUSHBUTTON | WS_TABSTOP,
            438, 6, 74, 15,
            IDOK,
            L"Search");

        t.item(
            kButton,
            BS_AUTOCHECKBOX | WS_TABSTOP,
            8, 25, 70, 10,
            kIdAllRadio,
            L"Radio Browser");

        t.item(
            kButton,
            BS_AUTOCHECKBOX | WS_TABSTOP,
            84, 25, 50, 10,
            kIdAllTunein,
            L"TuneIn");

        t.item(
            kButton,
            BS_AUTOCHECKBOX | WS_TABSTOP,
            140, 25, 50, 10,
            kIdAllIcecast,
            L"Icecast");

        t.item(
            kButton,
            BS_AUTOCHECKBOX | WS_TABSTOP,
            196, 25, 50, 10,
            kIdAllRcast,
            L"RCAST");

        t.item(
            kStatic,
            SS_LEFT,
            8, 194, 504, 20,
            kIdAllStatus,
            L"");

        t.item(
            kButton,
            BS_PUSHBUTTON | WS_TABSTOP,
            8, 214, 50, 14,
            kIdAllSelectAll,
            L"Select all");

        t.item(
            kButton,
            BS_PUSHBUTTON | WS_TABSTOP,
            62, 214, 80, 14,
            kIdAllImport,
            L"Import selected");

        t.item(
            kButton,
            BS_PUSHBUTTON | WS_TABSTOP,
            462, 214, 50, 14,
            IDCANCEL,
            L"Close");

        auto* state = new all_state;

        const HWND dlg = CreateDialogIndirectParamW(
            core_api::get_my_instance(),
            t.data(),
            owner,
            search_all_proc,
            reinterpret_cast<LPARAM>(state));

        if (dlg == nullptr)
        {
            delete state;
            return;
        }

        g_allWnd = dlg;

        ShowWindow(dlg, SW_SHOW);
        SetForegroundWindow(dlg);
    }
}

void utag_open_search_all(HWND owner)
{
    open_search_all(owner);
}

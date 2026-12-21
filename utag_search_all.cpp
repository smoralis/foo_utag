
#include "utag_radio.h"
#include "utag_tunein.h"

#include <algorithm>
#include <cstdlib>
#include <commctrl.h>
#include <iterator>
#include <set>
#include <vector>
#include <uxtheme.h>
#include "utag_theme.h"
#include "utag_listview.h"

#ifndef CB_SETCUEBANNER
#define CB_SETCUEBANNER (CBM_FIRST + 3)
#endif

#pragma comment(lib, "Comctl32.lib")
#pragma comment(lib, "UxTheme.lib")

// -----------------------------------------------------------------------------
// The "All" tab of File > Utag Input > Search Directories...
//
// One search box for every directory: Radio Browser, TuneIn, the Icecast
// directory, RCAST, Live365 and radio.net are searched together and the stations found are shown in a single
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
    constexpr int kIdAllLive365 = 1622;
    constexpr int kIdAllRadioNet = 1624;
    constexpr int kIdAllCountry = 1610;
    constexpr int kIdAllGenre = 1611;
    constexpr int kIdAllBitrateMin = 1612;
    constexpr int kIdAllBitrateMax = 1613;
    constexpr int kIdAllMaxResults = 1614;
    constexpr int kIdAllLabelTo = 1619;
    constexpr int kIdAllLabelKbps = 1620;
    constexpr UINT kMsgAllRelayout = WM_APP + 41; // re-lays out the rows after the host resized the pane

    // Keep the combined result table bounded for responsive rendering.
    constexpr size_t kAllListMax = 32767;

    enum class source_t
    {
        radio_browser,
        tunein,
        icecast,
        rcast,
        live365,
        radio_net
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

        // What the filters look at. Empty / zero when the directory does not say.
        int bitrate = 0;          // kbps
        std::string genre;        // genre or tags
        std::string countryText;  // country name and code
        std::string description;  // extra text for matching
        std::string nowPlaying;   // what is on now, when the directory says
        long long clicks = -1;    // Radio Browser click count; -1 = the directory does not say
        long long votes = -1;     // Radio Browser votes; -1 = the directory does not say
        int reliability = -1;     // TuneIn reliability in percent; -1 = the directory does not say
        std::string haystack;     // lower-case text the list filter looks at
    };

    // The options under the search box.
    struct search_filters
    {
        std::vector<std::string> country; // lower-case words, all must match
        std::vector<std::string> genre;
        int minBitrate = 0;  // 0 = no limit
        int maxBitrate = 0;
        int maxResults = 0;  // 0 = no cap

        bool bitrateFilter() const { return minBitrate > 0 || maxBitrate > 0; }
        bool textFilter() const { return !country.empty() || !genre.empty(); }
    };

    struct all_state
    {
        fb2k::CCoreDarkModeHooks darkHooks;
        std::vector<result_row> rows;
        std::vector<size_t> visible; // rows shown in the table (the list filter)
        std::string filter;          // text of the search box, as it narrows the table
        std::string status;          // status line of the last search
        std::string query;

        // Result table order; changed by clicking a column header.
        int sortColumn = -1;       // -1 = the order the search produced
        bool sortAscending = true;

        int optionTop = 0; // top of the directory row, in pixels (set by the first layout)
        int statusGap = -1; // from the list's bottom to the status line's top, in pixels (-1: not known)
    };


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

    // The status line is as tall as its text needs (mostly one line, sometimes two or three),
    // kept just above the buttons; what it does not need goes to the result list. (The pane
    // is designed with room for two lines, which with a large font is a wide empty band.)
    void fit_status_line(HWND dlg)
    {
        auto* state = reinterpret_cast<all_state*>(GetWindowLongPtrW(dlg, DWLP_USER));
        const HWND status = GetDlgItem(dlg, kIdAllStatus);
        const HWND list = GetDlgItem(dlg, kIdAllList);

        if (state == nullptr || status == nullptr || list == nullptr)
            return;

        const auto rect_in_dialog = [&](HWND control)
        {
            RECT r = {};
            GetWindowRect(control, &r);
            MapWindowPoints(nullptr, dlg, reinterpret_cast<POINT*>(&r), 2);
            return r;
        };

        const RECT statusRect = rect_in_dialog(status);
        const RECT listRect = rect_in_dialog(list);

        if (statusRect.bottom <= statusRect.top || listRect.bottom <= listRect.top)
            return;

        if (state->statusGap < 0)
            state->statusGap = (std::max)(0, static_cast<int>(statusRect.top - listRect.bottom));

        const HFONT font = reinterpret_cast<HFONT>(SendMessageW(status, WM_GETFONT, 0, 0));
        const HDC dc = GetDC(dlg);
        if (dc == nullptr)
            return;

        const HGDIOBJ oldFont = font != nullptr ? SelectObject(dc, font) : nullptr;

        TEXTMETRICW metrics = {};
        GetTextMetricsW(dc, &metrics);

        wchar_t text[4096] = {};
        const int length = GetWindowTextW(status, text, _countof(text));

        RECT calc = { 0, 0, (std::max)(static_cast<int>(statusRect.right - statusRect.left), 1), 0 };
        if (length > 0)
            DrawTextW(dc, text, length, &calc, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);

        if (oldFont != nullptr)
            SelectObject(dc, oldFont);
        ReleaseDC(dlg, dc);

        const int lineHeight = (std::max)(static_cast<int>(metrics.tmHeight), 1);
        const int lines = (std::min)((std::max)((static_cast<int>(calc.bottom) + lineHeight - 1) / lineHeight, 1), 3);
        const int height = lines * lineHeight + 2;

        // The bottom edge stays (just above the buttons); the top moves.
        const int top = statusRect.bottom - height;
        const int listBottom = top - state->statusGap;

        if (top != statusRect.top)
        {
            SetWindowPos(status, nullptr, statusRect.left, top,
                statusRect.right - statusRect.left, height, SWP_NOZORDER | SWP_NOACTIVATE);
        }

        if (listBottom != listRect.bottom)
        {
            SetWindowPos(list, nullptr, listRect.left, listRect.top,
                listRect.right - listRect.left,
                (std::max)(listBottom - static_cast<int>(listRect.top), 40),
                SWP_NOZORDER | SWP_NOACTIVATE);
        }
    }

    void set_status(HWND dlg, const std::string& text)
    {
        SetDlgItemTextW(dlg, kIdAllStatus, to_wide_safe(text).c_str());
        fit_status_line(dlg);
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

    // A whole-number field of a station, or -1 when it is missing.
    long long json_count(const json& object, const char* key)
    {
        const auto it = object.find(key);
        return (it != object.end() && it->is_number())
            ? static_cast<long long>(it->get<double>()) : -1;
    }

    // TuneIn's reliability text ("87") as a number, or -1 when it is empty or not a number.
    int parse_percent(const std::string& text)
    {
        const std::string digits = trim_ascii(text);

        if (digits.empty() || digits.find_first_not_of("0123456789") != std::string::npos)
            return -1;

        return static_cast<int>((std::min)(std::stol(digits), 100L));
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
        case source_t::rcast:         return "RCAST";
        case source_t::live365:       return "Live365";
        default:                      return "radio.net";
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

    // kbps from a JSON number or a numeric string; 0 when unknown.
    int bitrate_kbps(const json& value)
    {
        if (value.is_number())
            return value.get<double>() > 0 ? static_cast<int>(value.get<double>()) : 0;

        if (value.is_string())
        {
            const std::string text = value.get<std::string>();
            int number = 0;
            bool any = false;
            for (const char c : text)
            {
                if (c >= '0' && c <= '9')
                {
                    number = number * 10 + (c - '0');
                    any = true;
                    if (number > 100000)
                        break;
                }
                else if (any)
                {
                    break;
                }
            }
            return any ? number : 0;
        }

        return 0;
    }

    std::vector<std::string> split_words(const std::string& text)
    {
        std::vector<std::string> words;
        const std::string lowered = lowercase_ascii(text);

        size_t pos = 0;
        while (pos < lowered.size())
        {
            const size_t start = lowered.find_first_not_of(" \t\r\n,;", pos);
            if (start == std::string::npos)
                break;

            size_t end = lowered.find_first_of(" \t\r\n,;", start);
            if (end == std::string::npos)
                end = lowered.size();

            words.push_back(lowered.substr(start, end - start));
            pos = end;
        }

        return words;
    }

    bool contains_all(const std::string& haystack, const std::vector<std::string>& words)
    {
        for (const std::string& word : words)
        {
            if (haystack.find(word) == std::string::npos)
                return false;
        }
        return true;
    }

    // Country and genre use the directory's own field where it has one; a directory
    // that does not say (TuneIn, RCAST, Icecast for the country) is matched on the
    // station's name and description instead. A bitrate limit needs a known bitrate.
    bool row_passes(const result_row& row, const search_filters& f)
    {
        const std::string nameText = lowercase_ascii(row.name + " " + row.description);

        if (!f.country.empty())
        {
            const std::string text = row.countryText.empty() ? nameText : lowercase_ascii(row.countryText);
            if (!contains_all(text, f.country))
                return false;
        }

        if (!f.genre.empty())
        {
            const std::string text = row.genre.empty() ? nameText : lowercase_ascii(row.genre);
            if (!contains_all(text, f.genre))
                return false;
        }

        if (f.bitrateFilter())
        {
            if (row.bitrate <= 0)
                return false;
            if (f.minBitrate > 0 && row.bitrate < f.minBitrate)
                return false;
            if (f.maxBitrate > 0 && row.bitrate > f.maxBitrate)
                return false;
        }

        return true;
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
                    headerItem.mask = HDI_TEXT | HDI_FORMAT;
                    headerItem.pszText = text;
                    headerItem.cchTextMax = _countof(text);

                    Header_GetItem(
                        notification->hwndFrom,
                        static_cast<int>(draw->dwItemSpec),
                        &headerItem);

                    const bool sortUp = (headerItem.fmt & HDF_SORTUP) != 0;
                    const bool sortDown = (headerItem.fmt & HDF_SORTDOWN) != 0;

                    HFONT font = reinterpret_cast<HFONT>(
                        SendMessageW(notification->hwndFrom,
                            WM_GETFONT, 0, 0));

                    if (font != nullptr)
                    {
                        const HGDIOBJ oldFont = SelectObject(dc, font);

                        RECT textRect = rect;
                        textRect.left += 6;
                        textRect.right -= (sortUp || sortDown) ? 20 : 4;

                        DrawTextW(dc, text, -1, &textRect,
                            DT_LEFT | DT_VCENTER | DT_SINGLELINE |
                            DT_END_ELLIPSIS);

                        SelectObject(dc, oldFont);
                    }
                    else
                    {
                        RECT textRect = rect;
                        textRect.left += 6;
                        textRect.right -= (sortUp || sortDown) ? 20 : 4;

                        DrawTextW(dc, text, -1, &textRect,
                            DT_LEFT | DT_VCENTER | DT_SINGLELINE |
                            DT_END_ELLIPSIS);
                    }

                    if (sortUp || sortDown)
                    {
                        const int cx = rect.right - 12;
                        const int cy = (rect.top + rect.bottom) / 2;
                        POINT triangle[3];

                        if (sortUp)
                        {
                            triangle[0] = { cx - 4, cy + 2 };
                            triangle[1] = { cx + 4, cy + 2 };
                            triangle[2] = { cx, cy - 3 };
                        }
                        else
                        {
                            triangle[0] = { cx - 4, cy - 2 };
                            triangle[1] = { cx + 4, cy - 2 };
                            triangle[2] = { cx, cy + 3 };
                        }

                        HBRUSH arrowBrush = CreateSolidBrush(textColor);
                        const HGDIOBJ oldBrush = SelectObject(dc, arrowBrush);
                        const HGDIOBJ oldNullPen = SelectObject(dc, GetStockObject(NULL_PEN));

                        Polygon(dc, triangle, 3);

                        SelectObject(dc, oldNullPen);
                        SelectObject(dc, oldBrush);
                        DeleteObject(arrowBrush);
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

    void apply_list_theme(HWND list, bool dark, const utag_theme& theme)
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

            const COLORREF background = theme.valid ? theme.background : RGB(32, 32, 32);

            ListView_SetBkColor(list, background);
            ListView_SetTextBkColor(list, background);
            ListView_SetTextColor(list, theme.valid ? theme.text : RGB(228, 228, 228));
        }
        else
        {
            SetWindowTheme(list, L"Explorer", nullptr);

            if (header != nullptr)
                SetWindowTheme(header, L"Explorer", nullptr);

            const COLORREF background =
                theme.valid ? theme.background : GetSysColor(COLOR_WINDOW);

            ListView_SetBkColor(list, background);
            ListView_SetTextBkColor(list, background);
            ListView_SetTextColor(list,
                theme.valid ? theme.text : GetSysColor(COLOR_WINDOWTEXT));
        }

        InvalidateRect(list, nullptr, TRUE);

        if (header != nullptr)
            InvalidateRect(header, nullptr, TRUE);
    }

    // ---- searching Radio Browser and TuneIn (worker thread) -------------------------------

    class all_search_task : public threaded_process_callback
    {
    public:
        all_search_task(std::string query, bool radio, bool tunein, bool rcast, bool live365,
            bool radionet, int radioLimit)
            : m_query(std::move(query)), m_radio(radio), m_tunein(tunein), m_rcast(rcast),
            m_live365(live365), m_radionet(radionet),
            m_radioLimit(radioLimit > 0 ? radioLimit : 100000)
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

            if (m_live365)
            {
                status.set_item("Searching Live365...");
                guarded("Live365", [&] { search_live365(abort); });
            }

            if (m_radionet)
            {
                status.set_item("Searching radio.net...");
                guarded("radio.net", [&] { search_radionet(abort); });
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
                "/json/stations/search?hidebroken=true&order=clickcount&reverse=true&limit=" +
                std::to_string(m_radioLimit) + "&name=" +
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
                row.countryText = row.country + " " + json_text(station, "countrycode");

                if (row.country.empty())
                    row.country = json_text(station, "countrycode");

                row.bitrate = bitrate == station.end() ? 0 : bitrate_kbps(*bitrate);
                row.clicks = json_count(station, "clickcount");
                row.votes = json_count(station, "votes");
                row.genre = json_text(station, "tags");
                row.description = json_text(station, "language");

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

                // TuneIn's list says the format and bitrate of each station.
                row.bitrate = bitrate_kbps(json(e.bitrate));
                row.format = codec_info(e.formats, json(row.bitrate));
                row.label = make_label(row.source, e.name, row.format, {});
                row.candidate = { e.name, e.url, e.image, e.guideId };
                row.nowPlaying = e.playing;
                row.reliability = parse_percent(e.reliability);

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
                row.countryText = row.country;
                row.genre = json_text(hit.station, "genre");
                row.description = json_text(hit.station, "description");
                row.bitrate = bitrate_kbps(hit.station.value("bitrate", json()));
                row.nowPlaying = hit.song;
                row.label = make_label(row.source, hit.name, {}, row.country);
                row.station = std::move(hit.station);

                m_rows.push_back(std::move(row));
            }
        }

        // Live365 is searched by name only (its genres are chosen on its own tab).
        void search_live365(abort_callback& abort)
        {
            std::vector<live365_hit> hits;
            std::string error;

            if (!live365_search_by_name(m_query, abort, hits, error))
            {
                m_errors.push_back("Live365: " +
                    (error.empty() ? std::string("request failed") : error));
                return;
            }

            for (live365_hit& hit : hits)
            {
                result_row row;
                row.source = source_t::live365;
                row.name = hit.name;
                row.url = hit.url;
                row.streamKey = stream_key(row.url);
                row.genre = hit.genres;
                row.description = hit.description;
                row.bitrate = hit.bitrate;
                row.format = codec_info(hit.codec,
                    hit.bitrate > 0 ? json(hit.bitrate) : json());
                row.label = make_label(row.source, hit.name, row.format, {});
                row.station = std::move(hit.station);

                m_rows.push_back(std::move(row));
            }
        }

        // radio.net is searched by name or keyword (its first 100 matches). A station whose
        // stream address the search did not give gets it when it is imported.
        void search_radionet(abort_callback& abort)
        {
            std::vector<radionet_hit> hits;
            std::string error;

            if (!radionet_search_by_name(m_query, 100, abort, hits, error))
            {
                m_errors.push_back("radio.net: " +
                    (error.empty() ? std::string("request failed") : error));
                return;
            }

            for (radionet_hit& hit : hits)
            {
                result_row row;
                row.source = source_t::radio_net;
                row.name = hit.name;
                row.url = hit.url;
                row.streamKey = stream_key(row.url);
                row.country = hit.country;
                row.countryText = hit.country;
                row.genre = hit.genres;
                row.description = hit.description;
                row.bitrate = hit.bitrate;
                row.format = codec_info(hit.codec,
                    hit.bitrate > 0 ? json(hit.bitrate) : json());
                row.label = make_label(row.source, hit.name, row.format, hit.country);
                row.station = std::move(hit.station);

                m_rows.push_back(std::move(row));
            }
        }

        std::string m_query;
        bool m_radio;
        bool m_tunein;
        bool m_rcast;
        bool m_live365;
        bool m_radionet;
        int m_radioLimit;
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

    // Directory, Station, Genre, Format, Bitrate, Clicks, Votes, Reliability, Country,
    // Now playing. Bitrate, Clicks, Votes and Reliability are numbers (right-aligned).
    constexpr int kColumnCount = 10;

    bool is_number_column(int column)
    {
        return column >= 4 && column <= 7;
    }

    // Unknown values (-1) come first when ascending, last when descending.
    int compare_numbers(long long a, long long b)
    {
        return a < b ? -1 : (a > b ? 1 : 0);
    }

    // Arrow on the header of the column the table is sorted by.
    void update_sort_indicator(HWND list, const all_state& state)
    {
        const HWND header = ListView_GetHeader(list);

        if (header == nullptr)
            return;

        const int columns = Header_GetItemCount(header);

        for (int i = 0; i < columns; ++i)
        {
            HDITEMW item = {};
            item.mask = HDI_FORMAT;

            if (!Header_GetItem(header, i, &item))
                continue;

            item.fmt &= ~(HDF_SORTUP | HDF_SORTDOWN);

            if (i == state.sortColumn)
                item.fmt |= state.sortAscending ? HDF_SORTUP : HDF_SORTDOWN;

            Header_SetItem(header, i, &item);
        }
    }

    // The format text without its trailing "NNN kbps" (the codec on its own).
    std::string codec_part(const std::string& format)
    {
        std::string text = trim_ascii(format);

        if (text.size() < 4 || text.compare(text.size() - 4, 4, "kbps") != 0)
            return text;

        text = trim_ascii(text.substr(0, text.size() - 4));

        while (!text.empty() && text.back() >= '0' && text.back() <= '9')
            text.pop_back();

        return trim_ascii(text);
    }

    // <0, 0, >0 like compare_names, for one column of the table.
    int compare_rows(const result_row& a, const result_row& b, int column)
    {
        switch (column)
        {
        case 0:
            return compare_names(source_tag(a.source), source_tag(b.source));
        case 1:
            return compare_names(a.name, b.name);
        case 2:
            return compare_names(a.genre, b.genre);
        case 3:
            return compare_names(codec_part(a.format), codec_part(b.format));
        case 4: // unknown bitrates (0) come first when ascending, last when descending
            return a.bitrate < b.bitrate ? -1 : (a.bitrate > b.bitrate ? 1 : 0);
        case 5:
            return compare_numbers(a.clicks, b.clicks);
        case 6:
            return compare_numbers(a.votes, b.votes);
        case 7:
            return compare_numbers(a.reliability, b.reliability);
        case 8:
            return compare_names(a.country, b.country);
        case 9:
            return compare_names(a.nowPlaying, b.nowPlaying);
        default:
            return 0;
        }
    }

    // The search box also narrows the table while you type: the rows that match every
    // word of the box that was not already part of the last search (the directories
    // matched those, possibly on text the table does not show). All rows when nothing
    // was added to or changed in the box since the search.
    void apply_filter(all_state& state)
    {
        const std::vector<std::string> searched = split_words(state.query);
        const std::vector<std::string> typed = split_words(state.filter);
        std::vector<std::string> words;

        for (const std::string& word : typed)
        {
            if (std::find(searched.begin(), searched.end(), word) == searched.end())
                words.push_back(word);
        }

        state.visible.clear();
        state.visible.reserve(state.rows.size());

        for (size_t i = 0; i < state.rows.size(); ++i)
        {
            bool match = true;

            for (const std::string& word : words)
            {
                if (state.rows[i].haystack.find(word) == std::string::npos)
                {
                    match = false;
                    break;
                }
            }

            if (match)
                state.visible.push_back(i);
        }
    }

    // The status line: the last search, plus how many results the list filter leaves.
    void update_status(HWND dlg, const all_state& state)
    {
        std::string text = state.status;

        if (state.visible.size() != state.rows.size())
        {
            text += " Filter: showing " + std::to_string(state.visible.size()) +
                " of " + std::to_string(state.rows.size()) + ".";
        }

        set_status(dlg, text);
    }

    void render(HWND dlg, all_state& state)
    {
        const HWND list = GetDlgItem(dlg, kIdAllList);

        if (list == nullptr)
            return;

        apply_filter(state);

        SendMessageW(list, WM_SETREDRAW, FALSE, 0);
        ListView_DeleteAllItems(list);

        for (const size_t rowIndex : state.visible)
        {
            const result_row& row = state.rows[rowIndex];

            const std::wstring source = to_wide_safe(source_tag(row.source));
            const std::wstring name = to_wide_safe(row.name);
            const std::wstring format = to_wide_safe(codec_part(row.format));
            const std::wstring bitrate = row.bitrate > 0
                ? std::to_wstring(row.bitrate) + L" kbps" : std::wstring();
            const std::wstring clicks = row.clicks >= 0 ? std::to_wstring(row.clicks) : std::wstring();
            const std::wstring votes = row.votes >= 0 ? std::to_wstring(row.votes) : std::wstring();
            const std::wstring reliability = row.reliability >= 0
                ? std::to_wstring(row.reliability) + L"%" : std::wstring();
            const std::wstring genre = to_wide_safe(row.genre);
            const std::wstring country = to_wide_safe(row.country);
            const std::wstring playing = to_wide_safe(row.nowPlaying);

            LVITEMW item = {};
            item.mask = LVIF_TEXT;
            item.iItem = ListView_GetItemCount(list);
            item.iSubItem = 0;
            item.pszText = const_cast<wchar_t*>(source.c_str());

            const int index = ListView_InsertItem(list, &item);

            if (index >= 0)
            {
                ListView_SetItemText(list, index, 1, const_cast<wchar_t*>(name.c_str()));
                ListView_SetItemText(list, index, 2, const_cast<wchar_t*>(genre.c_str()));
                ListView_SetItemText(list, index, 3, const_cast<wchar_t*>(format.c_str()));
                ListView_SetItemText(list, index, 4, const_cast<wchar_t*>(bitrate.c_str()));
                ListView_SetItemText(list, index, 5, const_cast<wchar_t*>(clicks.c_str()));
                ListView_SetItemText(list, index, 6, const_cast<wchar_t*>(votes.c_str()));
                ListView_SetItemText(list, index, 7, const_cast<wchar_t*>(reliability.c_str()));
                ListView_SetItemText(list, index, 8, const_cast<wchar_t*>(country.c_str()));
                ListView_SetItemText(list, index, 9, const_cast<wchar_t*>(playing.c_str()));
            }
        }

        SendMessageW(list, WM_SETREDRAW, TRUE, 0);
        InvalidateRect(list, nullptr, TRUE);

        update_sort_indicator(list, state);
    }

    // The rows (indexes into state.rows) of the selected table lines.
    std::vector<int> selected_rows(HWND dlg, const all_state& state)
    {
        std::vector<int> rows;

        for (const int item : selected_indices(dlg))
        {
            if (item >= 0 && static_cast<size_t>(item) < state.visible.size())
                rows.push_back(static_cast<int>(state.visible[static_cast<size_t>(item)]));
        }

        return rows;
    }

    // Sorts the result rows by a column and shows them again. The selected stations
    // stay selected.
    void sort_by_column(HWND dlg, all_state& state, int column)
    {
        const HWND list = GetDlgItem(dlg, kIdAllList);

        if (list == nullptr || column < 0 || column >= kColumnCount || state.rows.empty())
            return;

        // Same column again reverses the order.
        if (column == state.sortColumn)
            state.sortAscending = !state.sortAscending;
        else
        {
            state.sortColumn = column;
            state.sortAscending = true;
        }

        std::vector<char> wasSelected(state.rows.size(), 0);

        for (const int index : selected_rows(dlg, state))
        {
            if (index >= 0 && static_cast<size_t>(index) < wasSelected.size())
                wasSelected[static_cast<size_t>(index)] = 1;
        }

        std::vector<size_t> order(state.rows.size());

        for (size_t i = 0; i < order.size(); ++i)
            order[i] = i;

        const bool ascending = state.sortAscending;

        std::stable_sort(order.begin(), order.end(),
            [&](size_t x, size_t y)
            {
                const result_row& a = state.rows[x];
                const result_row& b = state.rows[y];

                int result = compare_rows(a, b, column);

                if (!ascending)
                    result = -result;

                if (result == 0 && column != 1)
                    result = compare_names(a.name, b.name); // same value: by station name

                return result < 0;
            });

        std::vector<result_row> sorted;
        sorted.reserve(state.rows.size());

        for (const size_t index : order)
            sorted.push_back(std::move(state.rows[index]));

        state.rows = std::move(sorted);

        render(dlg, state);

        for (size_t item = 0; item < state.visible.size(); ++item)
        {
            if (wasSelected[order[state.visible[item]]])
                ListView_SetItemState(list, static_cast<int>(item), LVIS_SELECTED, LVIS_SELECTED);
        }
    }


    // "w0,w1,..." from the settings; false when missing or not usable.
    bool parse_column_widths(HWND dlg, int (&widths)[kColumnCount])
    {
        const char* text = utag_pane_columns_load(dlg, utag_pane_columns::all);

        if (text == nullptr || *text == 0)
            return false;

        int count = 0;
        const char* p = text;

        while (*p != 0 && count < kColumnCount)
        {
            char* end = nullptr;
            const long value = strtol(p, &end, 10);

            if (end == p || value < 0 || (value > 0 && value < 10) || value > 3000)
                return false;

            widths[count++] = static_cast<int>(value);
            p = end;

            if (*p == ',')
                ++p;
        }

        if (count != kColumnCount)
            return false;

        // Never open the table with every column hidden.
        return std::any_of(std::begin(widths), std::end(widths), [](int w) { return w > 0; });
    }

    void save_column_widths(HWND dlg)
    {
        const HWND list = GetDlgItem(dlg, kIdAllList);

        if (list == nullptr)
            return;

        std::string text;
        bool usable = false;

        for (int i = 0; i < kColumnCount; ++i)
        {
            int width = ListView_GetColumnWidth(list, i);

            // A hidden column is saved as 0, one dragged to a sliver as 10
            // (see utag_listview_widths_text).
            if (width >= 10)
                usable = true;
            else if (width > 0)
                width = 10;
            else
                width = 0;

            if (i > 0)
                text += ',';

            text += std::to_string(width);
        }

        if (usable) // otherwise the table is already torn down
            utag_pane_columns_save(dlg, utag_pane_columns::all, text.c_str());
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
            LVS_REPORT | LVS_SHOWSELALWAYS,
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
            L"Genre",
            L"Format",
            L"Bitrate",
            L"Clicks",
            L"Votes",
            L"Reliability",
            L"Country",
            L"Now playing"
        };

        const int widths[] = { 74, 100, 70, 40, 45, 40, 36, 48, 55, 120 };

        // Widths saved when the window was last closed (pixels), if any.
        int saved[kColumnCount] = {};
        const bool haveSaved = parse_column_widths(dlg, saved);

        for (int i = 0; i < kColumnCount; ++i)
        {
            RECT columnBounds = { 0, 0, widths[i], 0 };
            MapDialogRect(dlg, &columnBounds);

            LVCOLUMNW column = {};
            column.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_FMT;
            column.fmt = is_number_column(i) ? LVCFMT_RIGHT : LVCFMT_LEFT;
            column.pszText = const_cast<wchar_t*>(names[i]);
            column.cx = haveSaved ? saved[i] : columnBounds.right;

            ListView_InsertColumn(list, i, &column);
        }

        // Right-click on the header: show or hide columns. Hidden columns come back with
        // their designed widths.
        {
            std::vector<int> defaults;

            for (int i = 0; i < kColumnCount; ++i)
            {
                RECT columnBounds = { 0, 0, widths[i], 0 };
                MapDialogRect(dlg, &columnBounds);
                defaults.push_back(columnBounds.right);
            }

            utag_listview_enable_column_menu(list, defaults);
        }

        // Apply the theme only after the ListView and header exist.
        // Colors and list font of the active user interface (DUI / CUI).
        const utag_theme theme = utag_get_theme();
        utag_theme_apply_font(list, theme);
        utag_theme_apply_font_to_dialog(dlg, theme); // all text in the window
        apply_list_theme(list,
            theme.valid ? utag_theme_is_dark(theme) : dialog_is_dark(dlg), theme);
        utag_theme_listview_attach(dlg, list, theme); // the UI's selection colors

        // Make the boxes and buttons fit the font in use (large fonts, high DPI).
        utag_theme_fit_pane_to_font(dlg, kIdAllList);
    }

    // ---- the options under the search box ----------------------------------------------

    // Offered by the Country drop-down; any other text can be typed in as well.
    const wchar_t* const kCountryNames[] =
    {
        L"Afghanistan", L"Albania", L"Algeria", L"Andorra", L"Angola", L"Argentina", L"Armenia",
        L"Australia", L"Austria", L"Azerbaijan", L"Bahamas", L"Bahrain", L"Bangladesh", L"Barbados",
        L"Belarus", L"Belgium", L"Belize", L"Benin", L"Bhutan", L"Bolivia", L"Bosnia and Herzegovina",
        L"Botswana", L"Brazil", L"Brunei", L"Bulgaria", L"Burkina Faso", L"Burundi", L"Cambodia",
        L"Cameroon", L"Canada", L"Cape Verde", L"Central African Republic", L"Chad", L"Chile", L"China",
        L"Colombia", L"Comoros", L"Congo", L"Costa Rica", L"Croatia", L"Cuba", L"Cyprus", L"Czech Republic",
        L"Denmark", L"Djibouti", L"Dominican Republic", L"Ecuador", L"Egypt", L"El Salvador",
        L"Equatorial Guinea", L"Eritrea", L"Estonia", L"Eswatini", L"Ethiopia", L"Fiji", L"Finland",
        L"France", L"Gabon", L"Gambia", L"Georgia", L"Germany", L"Ghana", L"Greece", L"Guatemala", L"Guinea",
        L"Guyana", L"Haiti", L"Honduras", L"Hong Kong", L"Hungary", L"Iceland", L"India", L"Indonesia",
        L"Iran", L"Iraq", L"Ireland", L"Israel", L"Italy", L"Ivory Coast", L"Jamaica", L"Japan", L"Jordan",
        L"Kazakhstan", L"Kenya", L"Kosovo", L"Kuwait", L"Kyrgyzstan", L"Laos", L"Latvia", L"Lebanon",
        L"Lesotho", L"Liberia", L"Libya", L"Liechtenstein", L"Lithuania", L"Luxembourg", L"Macao",
        L"Madagascar", L"Malawi", L"Malaysia", L"Maldives", L"Mali", L"Malta", L"Mauritania", L"Mauritius",
        L"Mexico", L"Moldova", L"Monaco", L"Mongolia", L"Montenegro", L"Morocco", L"Mozambique", L"Myanmar",
        L"Namibia", L"Nepal", L"Netherlands", L"New Zealand", L"Nicaragua", L"Niger", L"Nigeria",
        L"North Korea", L"North Macedonia", L"Norway", L"Oman", L"Pakistan", L"Palestine", L"Panama",
        L"Papua New Guinea", L"Paraguay", L"Peru", L"Philippines", L"Poland", L"Portugal", L"Puerto Rico",
        L"Qatar", L"Romania", L"Russia", L"Rwanda", L"Saudi Arabia", L"Senegal", L"Serbia", L"Seychelles",
        L"Sierra Leone", L"Singapore", L"Slovakia", L"Slovenia", L"Somalia", L"South Africa", L"South Korea",
        L"South Sudan", L"Spain", L"Sri Lanka", L"Sudan", L"Suriname", L"Sweden", L"Switzerland", L"Syria",
        L"Taiwan", L"Tajikistan", L"Tanzania", L"Thailand", L"Togo", L"Trinidad and Tobago", L"Tunisia",
        L"Turkey", L"Turkmenistan", L"Uganda", L"Ukraine", L"United Arab Emirates", L"United Kingdom",
        L"United States", L"Uruguay", L"Uzbekistan", L"Venezuela", L"Vietnam", L"Yemen", L"Zambia",
        L"Zimbabwe",
    };


    std::string read_item_text(HWND dlg, int id)
    {
        wchar_t buf[256] = {};
        GetDlgItemTextW(dlg, id, buf, _countof(buf));

        try
        {
            return trim_ascii(wide_to_utf8(buf));
        }
        catch (...)
        {
            return {};
        }
    }

    // A positive whole number from an edit box; 0 when empty or not a number.
    int read_item_number(HWND dlg, int id)
    {
        const std::string text = read_item_text(dlg, id);

        long long number = 0;
        bool any = false;

        for (const char c : text)
        {
            if (c < '0' || c > '9')
                break;

            number = number * 10 + (c - '0');
            any = true;

            if (number > 1000000)
                break;
        }

        if (!any)
            return 0;

        return static_cast<int>((std::min)(number, 1000000LL));
    }

    search_filters read_filters(HWND dlg)
    {
        search_filters f;
        f.country = split_words(read_item_text(dlg, kIdAllCountry));
        f.genre = split_words(read_item_text(dlg, kIdAllGenre));
        f.minBitrate = read_item_number(dlg, kIdAllBitrateMin);
        f.maxBitrate = read_item_number(dlg, kIdAllBitrateMax);
        f.maxResults = read_item_number(dlg, kIdAllMaxResults);
        return f;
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
        const bool useLive365 = is_checked(dlg, kIdAllLive365);
        const bool useRadioNet = is_checked(dlg, kIdAllRadioNet);
        const search_filters filters = read_filters(dlg);

        if (!useRadio && !useTunein && !useIcecast && !useRcast && !useLive365 && !useRadioNet)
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
                    row.bitrate = bitrate == hit.station.end() ? bitrate_kbps(json(hit.bitrate))
                        : bitrate_kbps(*bitrate);
                    row.genre = hit.genre;
                    row.description = json_text(hit.station, "description");
                    row.nowPlaying = json_text(hit.station, "current_song");
                    row.url = url;
                    row.label = make_label(row.source, hit.name, row.format, {});
                    row.station = std::move(hit.station);

                    rows.push_back(std::move(row));
                }
            }
        }

        if (useRadio || useTunein || useRcast || useLive365 || useRadioNet)
        {
            service_ptr_t<all_search_task> task =
                new service_impl_t<all_search_task>(
                    query, useRadio, useTunein, useRcast, useLive365, useRadioNet,
                    // Radio Browser can be asked for just the first N; not when the
                    // results are filtered afterwards.
                    (filters.maxResults > 0 && !filters.textFilter() &&
                        !filters.bitrateFilter())
                    ? filters.maxResults : 0);

            const bool completed = utag_run_modal(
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

        // Country, genre and bitrate filters.
        size_t hiddenByFilters = 0;

        if (filters.textFilter() || filters.bitrateFilter())
        {
            const size_t before = rows.size();

            rows.erase(
                std::remove_if(rows.begin(), rows.end(),
                    [&](const result_row& row) { return !row_passes(row, filters); }),
                rows.end());

            hiddenByFilters = before - rows.size();
        }

        std::stable_sort(rows.begin(), rows.end(),
            [&](const result_row& a, const result_row& b)
            {
                return compare_names(a.name, b.name) < 0;
            });

        // Optional cap on the number of results.
        bool capped = false;

        if (filters.maxResults > 0 && rows.size() > static_cast<size_t>(filters.maxResults))
        {
            rows.resize(static_cast<size_t>(filters.maxResults));
            capped = true;
        }

        if (rows.size() > kAllListMax)
            rows.resize(kAllListMax);

        size_t counts[6] = { 0, 0, 0, 0, 0, 0 };

        for (const result_row& row : rows)
            ++counts[static_cast<int>(row.source)];

        for (result_row& row : rows)
        {
            row.haystack = lowercase_ascii(
                std::string(source_tag(row.source)) + " " + row.name + " " + row.genre + " " +
                row.format + " " + (row.bitrate > 0 ? std::to_string(row.bitrate) + " kbps" : std::string()) +
                " " + row.country + " " + row.countryText + " " + row.nowPlaying + " " + row.description);
        }

        state.rows = std::move(rows);
        state.query = query;
        state.filter = query; // nothing to narrow yet

        // A new search starts sorted by station name (as the rows were just ordered).
        state.sortColumn = 1;
        state.sortAscending = true;

        render(dlg, state);

        std::string status =
            std::to_string(state.rows.size()) + " stations";

        if (capped)
            status += " (first " + std::to_string(filters.maxResults) + ")";

        if (!state.rows.empty())
        {
            status += " (Radio Browser " + std::to_string(counts[0]) +
                ", TuneIn " + std::to_string(counts[1]) +
                ", Icecast " + std::to_string(counts[2]) +
                ", RCAST " + std::to_string(counts[3]) +
                ", Live365 " + std::to_string(counts[4]) +
                ", radio.net " + std::to_string(counts[5]) + ")";
        }

        status += ".";

        if (hiddenByFilters > 0)
            status += " " + std::to_string(hiddenByFilters) + " hidden by the filters.";

        for (const std::string& e : errors)
            status += " " + e + ".";

        state.status = status;
        update_status(dlg, state);

        if (!state.rows.empty())
            SetFocus(GetDlgItem(dlg, kIdAllList));
    }

    // ---- importing -----------------------------------------------------------------------

    void import_selected(HWND dlg, all_state& state)
    {
        std::vector<json> radioStations;
        std::vector<json> icecastStations;
        std::vector<json> rcastStations;
        std::vector<json> live365Stations;
        std::vector<json> radionetStations;
        std::vector<tunein_candidate> tuneinStations;

        for (const int index : selected_rows(dlg, state))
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

            case source_t::live365:
                live365Stations.push_back(row.station);
                break;

            case source_t::radio_net:
                radionetStations.push_back(row.station);
                break;
            }
        }

        const size_t count =
            radioStations.size() +
            icecastStations.size() +
            tuneinStations.size() +
            rcastStations.size() +
            live365Stations.size() +
            radionetStations.size();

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
        std::string importNote; // what could not be imported (radio.net stations without a stream)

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

        if (!live365Stations.empty())
        {
            radio_start_import_stations(
                "Live365",
                "Live365" + suffix,
                std::move(live365Stations),
                parentFolder,
                true,
                true);
        }

        if (!radionetStations.empty())
        {
            // Stations the search found without a stream address get it now.
            std::string note;
            if (!radionet_resolve_stations(dlg, radionetStations, note))
            {
                set_status(dlg, "Cancelled.");
                return;
            }

            if (!radionetStations.empty())
            {
                radio_start_import_stations(
                    "radio.net",
                    "radio.net" + suffix,
                    std::move(radionetStations),
                    parentFolder,
                    true,
                    true);
            }

            if (!note.empty())
                importNote += " " + note;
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
            "Importing " + std::to_string(count) + " station(s)..." + importNote);
    }

    // The rows of the pane are laid out here, in pixels, after the user interface's font
    // was applied (it is often wider than the 8 pt Segoe UI the dialog was designed in):
    //   row 1  search box, the filters (Country, Genre, Bitrate min to max, Max results)
    //          and the Search button
    //   row 2  the directory check boxes
    // and the result list starts below the last row. The filter boxes have no captions of their
    // own: they carry a cue text (Country, Genre, Min, Max, Max results). Country is a
    // drop-down list of countries that also takes free text.
    // Runs again after the host resized the pane.
    void layout_option_rows(HWND dlg)
    {
        const int checkIds[] = { kIdAllRadio, kIdAllTunein, kIdAllIcecast, kIdAllRcast, kIdAllLive365, kIdAllRadioNet };
        const int filterIds[] = {
            kIdAllCountry, kIdAllGenre, kIdAllBitrateMin, kIdAllLabelTo,
            kIdAllBitrateMax, kIdAllLabelKbps, kIdAllMaxResults };

        auto* state = reinterpret_cast<all_state*>(GetWindowLongPtrW(dlg, DWLP_USER));

        const HWND first = GetDlgItem(dlg, checkIds[0]);
        const HWND search = GetDlgItem(dlg, kIdAllSearch);
        const HWND button = GetDlgItem(dlg, IDOK);
        if (first == nullptr || search == nullptr || button == nullptr || state == nullptr)
            return;

        const auto rect_in_dialog = [&](HWND control)
        {
            RECT r = {};
            GetWindowRect(control, &r);
            MapWindowPoints(nullptr, dlg, reinterpret_cast<POINT*>(&r), 2);
            return r;
        };

        const RECT firstRect = rect_in_dialog(first);
        const RECT searchRect = rect_in_dialog(search);
        const RECT buttonRect = rect_in_dialog(button);

        // Row 2 sits where the template put the check boxes.
        if (state->optionTop == 0)
            state->optionTop = firstRect.top;

        const HDC dc = GetDC(dlg);
        if (dc == nullptr)
            return;

        const HFONT font = reinterpret_cast<HFONT>(SendMessageW(first, WM_GETFONT, 0, 0));
        const HGDIOBJ oldFont = font != nullptr ? SelectObject(dc, font) : nullptr;

        TEXTMETRICW metrics = {};
        GetTextMetricsW(dc, &metrics);

        const auto textWidth = [&](HWND control)
        {
            wchar_t text[96] = {};
            GetWindowTextW(control, text, _countof(text));

            SIZE extent = {};
            GetTextExtentPoint32W(dc, text, static_cast<int>(wcslen(text)), &extent);
            return static_cast<int>(extent.cx);
        };

        const int average = metrics.tmAveCharWidth;
        const int gap = 9;       // between boxes
        const int tight = 4;     // around "to" and "kbps"
        const int editTop = searchRect.top;
        const int editHeight = searchRect.bottom - searchRect.top;
        const int labelTop = editTop + (editHeight - metrics.tmHeight) / 2;

        // Row 1: the filters sit between the search box and the Search button.
        const int dropArrow = GetSystemMetrics(SM_CXVSCROLL);
        const int countryWidth = average * 10 + 10 + dropArrow; // a drop-down box
        const int genreWidth = average * 10 + 10;
        const int bitrateWidth = average * 5 + 10;
        const int toWidth = textWidth(GetDlgItem(dlg, kIdAllLabelTo)) + 2;
        const int kbpsWidth = textWidth(GetDlgItem(dlg, kIdAllLabelKbps)) + 2;
        const int maxWidth = average * 11 + 10;

        const int glyph = GetSystemMetrics(SM_CXMENUCHECK) + 8; // check mark and its gap
        const int total = countryWidth + gap + genreWidth + gap + bitrateWidth + tight + toWidth +
            tight + bitrateWidth + tight + kbpsWidth + gap + maxWidth;

        // Where the filters start (the Country box). Never squeeze the search box below a
        // usable width. The search box ends where the filters begin.
        const int minSearch = average * 14;
        const int countryX = (std::max)(static_cast<int>(buttonRect.left) - gap - total,
            static_cast<int>(searchRect.left) + minSearch + gap);

        const int searchRight = countryX - gap;

        {
            int x = countryX;

            const auto place_edit = [&](int id, int width)
            {
                const HWND edit = GetDlgItem(dlg, id);
                if (edit != nullptr)
                    SetWindowPos(edit, nullptr, x, editTop, width, editHeight, SWP_NOZORDER | SWP_NOACTIVATE);
                x += width;
            };

            const auto place_label = [&](int id, int width)
            {
                const HWND label = GetDlgItem(dlg, id);
                if (label != nullptr)
                    SetWindowPos(label, nullptr, x, labelTop, width, metrics.tmHeight, SWP_NOZORDER | SWP_NOACTIVATE);
                x += width;
            };

            // The Country drop-down: its window height also sets how tall the list drops.
            {
                const HWND combo = GetDlgItem(dlg, kIdAllCountry);
                if (combo != nullptr)
                {
                    SendMessageW(combo, CB_SETITEMHEIGHT, static_cast<WPARAM>(-1), (std::max)(editHeight - 6, 8));
                    SetWindowPos(combo, nullptr, x, editTop, countryWidth, editHeight + average * 30,
                        SWP_NOZORDER | SWP_NOACTIVATE);
                    SendMessageW(combo, CB_SETDROPPEDWIDTH, average * 28, 0);
                }
                x += countryWidth;
            }

            x += gap;
            place_edit(kIdAllGenre, genreWidth);
            x += gap;
            place_edit(kIdAllBitrateMin, bitrateWidth);
            x += tight;
            place_label(kIdAllLabelTo, toWidth);
            x += tight;
            place_edit(kIdAllBitrateMax, bitrateWidth);
            x += tight;
            place_label(kIdAllLabelKbps, kbpsWidth);
            x += gap;
            place_edit(kIdAllMaxResults, maxWidth);
        }

        SetWindowPos(search, nullptr, searchRect.left, searchRect.top,
            (std::max)(searchRight - static_cast<int>(searchRect.left), 40), editHeight,
            SWP_NOZORDER | SWP_NOACTIVATE);

        // The directory check boxes' row.
        const int checkTop = state->optionTop;
        const int checkHeight = (std::max)(static_cast<int>(firstRect.bottom - firstRect.top),
            static_cast<int>(metrics.tmHeight) + 2);
        const int boxGap = 14;

        // Row 2: the directory check boxes, where the template put them.
        const int directoryIds[] = { kIdAllRadio, kIdAllTunein, kIdAllIcecast, kIdAllRcast, kIdAllLive365, kIdAllRadioNet };
        const int left = firstRect.left;
        const int directoriesTop = checkTop;
        const int rowsBottom = directoriesTop + checkHeight;

        int x = left;
        for (const int id : directoryIds)
        {
            const HWND box = GetDlgItem(dlg, id);
            if (box == nullptr)
                continue;

            const int width = glyph + textWidth(box);
            SetWindowPos(box, nullptr, x, directoriesTop, width, checkHeight, SWP_NOZORDER | SWP_NOACTIVATE);
            x += width + boxGap;
        }

        if (oldFont != nullptr)
            SelectObject(dc, oldFont);
        ReleaseDC(dlg, dc);

        // The result list starts below row 2 and keeps its bottom edge.
        const HWND list = GetDlgItem(dlg, kIdAllList);
        if (list != nullptr)
        {
            const RECT listRect = rect_in_dialog(list);
            const int top = rowsBottom + 8;

            if (listRect.top != top)
            {
                SetWindowPos(list, nullptr, listRect.left, top,
                    listRect.right - listRect.left,
                    (std::max)(static_cast<int>(listRect.bottom) - top, 40),
                    SWP_NOZORDER | SWP_NOACTIVATE);
            }
        }

        fit_status_line(dlg); // after the host placed the list and the line at their designed size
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

            // Apply dark-mode hooks to existing dialog controls first.
            state->darkHooks.AddDialogWithControls(dlg);

            // Create the ListView after the hooks have been applied.
            create_results_table(dlg);

            layout_option_rows(dlg); // after the UI font was applied

            SendDlgItemMessageW(dlg, kIdAllSearch, EM_SETCUEBANNER, TRUE,
                reinterpret_cast<LPARAM>(L"Press Enter to search all directories; typing also narrows the list"));
            SendDlgItemMessageW(dlg, kIdAllCountry, CB_SETCUEBANNER, 0,
                reinterpret_cast<LPARAM>(L"Country"));

            for (const wchar_t* name : kCountryNames)
                SendDlgItemMessageW(dlg, kIdAllCountry, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(name));
            SendDlgItemMessageW(dlg, kIdAllGenre, EM_SETCUEBANNER, FALSE,
                reinterpret_cast<LPARAM>(L"Genre"));
            SendDlgItemMessageW(dlg, kIdAllBitrateMin, EM_SETCUEBANNER, FALSE,
                reinterpret_cast<LPARAM>(L"Min"));
            SendDlgItemMessageW(dlg, kIdAllBitrateMax, EM_SETCUEBANNER, FALSE,
                reinterpret_cast<LPARAM>(L"Max"));
            SendDlgItemMessageW(dlg, kIdAllMaxResults, EM_SETCUEBANNER, FALSE,
                reinterpret_cast<LPARAM>(L"Max results"));

            {
                // The directory boxes keep their state from the last time.
                const int services = utag_pane_services_load(dlg);
                const int ids[] = { kIdAllRadio, kIdAllTunein, kIdAllIcecast, kIdAllRcast, kIdAllLive365, kIdAllRadioNet };

                for (int i = 0; i < 6; ++i)
                    CheckDlgButton(dlg, ids[i],
                        (services & (1 << i)) != 0 ? BST_CHECKED : BST_UNCHECKED);
            }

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

            // The search box also narrows the table while typing.
            if (id == kIdAllSearch)
            {
                if (HIWORD(wp) == EN_CHANGE && !state->rows.empty())
                {
                    state->filter = read_search_box(dlg);
                    render(dlg, *state);
                    update_status(dlg, *state);
                }

                return TRUE;
            }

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
                utag_search_window_close(dlg);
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

                if (header != nullptr &&
                    header->idFrom == kIdAllList &&
                    header->code == LVN_COLUMNCLICK)
                {
                    const auto* click = reinterpret_cast<const NMLISTVIEW*>(lp);
                    sort_by_column(dlg, *state, click->iSubItem);
                    return TRUE;
                }
            }
            break;

        case WM_SIZE:
            // The host sets the list's size from the pane's designed layout right after this;
            // the rows are laid out again once it is done.
            PostMessageW(dlg, kMsgAllRelayout, 0, 0);
            break;

        case WM_SHOWWINDOW:
            // The host places the controls at their designed size when it shows the pane.
            if (wp != 0)
                PostMessageW(dlg, kMsgAllRelayout, 0, 0);
            break;

        case kMsgAllRelayout:
            layout_option_rows(dlg);
            return TRUE;

        case WM_DESTROY:
            save_column_widths(dlg);
            {
                const int ids[] = { kIdAllRadio, kIdAllTunein, kIdAllIcecast, kIdAllRcast, kIdAllLive365, kIdAllRadioNet };
                int services = 0;

                for (int i = 0; i < 6; ++i)
                {
                    if (IsDlgButtonChecked(dlg, ids[i]) == BST_CHECKED)
                        services |= 1 << i;
                }

                utag_pane_services_save(dlg, services);
            }
            break;

        case WM_NCDESTROY:
            SetWindowLongPtrW(dlg, DWLP_USER, 0);
            delete state;
            break;

        default:
            break;
        }

        return FALSE;
    }

    // Creates the "All" pane: a child dialog of the unified Search window.
    HWND create_search_all_pane(HWND parent)
    {
        constexpr WORD kButton = 0x0080;
        constexpr WORD kEdit = 0x0081;
        constexpr WORD kStatic = 0x0082;
        constexpr WORD kCombo = 0x0085;

        dialog_template t;

        t.begin(
            WS_CHILD | DS_CONTROL,
            0, 0, kUtagPaneWidth, kUtagPaneHeight,
            L"",
            L"Segoe UI",
            8);

        t.item(
            kEdit,
            ES_AUTOHSCROLL | WS_BORDER | WS_TABSTOP,
            8, 7, 424, 13,
            kIdAllSearch,
            L"");

        // Filters, on the search row (positions and sizes are set by layout_option_rows).
        t.item(kCombo, CBS_DROPDOWN | CBS_AUTOHSCROLL | CBS_NOINTEGRALHEIGHT | WS_VSCROLL | WS_TABSTOP, 200, 7, 50, 100, kIdAllCountry, L"");
        t.item(kEdit, ES_AUTOHSCROLL | WS_BORDER | WS_TABSTOP, 244, 7, 40, 13, kIdAllGenre, L"");
        t.item(kEdit, ES_AUTOHSCROLL | ES_NUMBER | WS_BORDER | WS_TABSTOP, 288, 7, 28, 13, kIdAllBitrateMin, L"");
        t.item(kStatic, SS_LEFT, 318, 8, 10, 10, kIdAllLabelTo, L"to");
        t.item(kEdit, ES_AUTOHSCROLL | ES_NUMBER | WS_BORDER | WS_TABSTOP, 330, 7, 28, 13, kIdAllBitrateMax, L"");
        t.item(kStatic, SS_LEFT, 362, 8, 20, 10, kIdAllLabelKbps, L"kbps");
        t.item(kEdit, ES_AUTOHSCROLL | ES_NUMBER | WS_BORDER | WS_TABSTOP, 386, 7, 44, 13, kIdAllMaxResults, L"");

        t.item(
            kButton,
            BS_PUSHBUTTON | WS_TABSTOP,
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
            kButton,
            BS_AUTOCHECKBOX | WS_TABSTOP,
            250, 25, 50, 10,
            kIdAllLive365,
            L"Live365");

        t.item(
            kButton,
            BS_AUTOCHECKBOX | WS_TABSTOP,
            304, 25, 50, 10,
            kIdAllRadioNet,
            L"radio.net");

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

        auto* state = new all_state;

        const HWND dlg = CreateDialogIndirectParamW(
            core_api::get_my_instance(),
            t.data(),
            parent,
            search_all_proc,
            reinterpret_cast<LPARAM>(state));

        if (dlg == nullptr)
        {
            delete state;
            return nullptr;
        }

        return dlg;
    }
}

HWND utag_create_search_all_pane(HWND parent)
{
    return create_search_all_pane(parent);
}

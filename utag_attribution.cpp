#include "utag_ui.h"
#include "utag_theme.h"

#include <commctrl.h>
#include <shellapi.h>

#include <algorithm>
#include <cwchar>
#include <string>
#include <vector>

// -----------------------------------------------------------------------------
// Attribution
//
// A line of text at the bottom-right of every tab of the Search window and the Search
// panel that names the directory the tab gets its stations from and links to the
// directory's official web page ("Data from Radio Browser"). The All tab names all of
// them. There are no logos: only text, in the user interface's font and colours.
//
// It is one small control made by utag_attribution_attach() when a tab is created and
// moved by utag_attribution_place() whenever the tab is laid out, so no tab needs to
// know about it. It paints itself (the parts that are links are underlined and coloured)
// and opens the link in the default browser when clicked. When the tab is too narrow for
// it to fit next to the buttons of the bottom row, it is hidden.
// -----------------------------------------------------------------------------

namespace
{
    constexpr int kIdAttribution = 1899;
    constexpr UINT_PTR kSubclassId = 0x55415454;

    struct directory
    {
        const wchar_t* title; // the tab's title (utag_search_pane_title)
        const wchar_t* name;  // how the directory is named in the text
        const wchar_t* url;   // its official page
    };

    const directory kDirectories[] =
    {
        { L"Radio Browser", L"Radio Browser",    L"https://www.radio-browser.info/" },
        { L"TuneIn",        L"TuneIn",           L"https://tunein.com/" },
        { L"Icecast",       L"Icecast Directory", L"https://dir.xiph.org/" },
        { L"RCAST",         L"RCAST",            L"https://dir.rcast.net/" },
        { L"Live365",       L"Live365",          L"https://live365.com/" },
        { L"radio.net",     L"radio.net",        L"https://www.radio.net/" },
    };

    struct segment
    {
        std::wstring text;
        const wchar_t* url = nullptr; // null: plain text
        RECT rect = {};               // in the control's client area
    };

    struct attribution
    {
        std::vector<segment> segments;
        SIZE size = {};
        COLORREF textColor = 0;
        COLORREF linkColor = 0;
        HFONT underlined = nullptr; // owned
    };

    void add_plain(attribution& a, const wchar_t* text)
    {
        segment s;
        s.text = text;
        a.segments.push_back(std::move(s));
    }

    void add_link(attribution& a, const directory& d)
    {
        segment s;
        s.text = d.name;
        s.url = d.url;
        a.segments.push_back(std::move(s));
    }

    // Lays the segments out in one line and fills in the size.
    void measure(HWND control, attribution& a)
    {
        HDC dc = GetDC(control);
        const HFONT font = reinterpret_cast<HFONT>(SendMessageW(control, WM_GETFONT, 0, 0));
        const HGDIOBJ old = SelectObject(dc, font != nullptr ? font : GetStockObject(DEFAULT_GUI_FONT));

        int x = 0;
        int height = 0;

        for (segment& s : a.segments)
        {
            SIZE extent = {};
            GetTextExtentPoint32W(dc, s.text.c_str(), static_cast<int>(s.text.size()), &extent);

            s.rect = { x, 0, x + extent.cx, extent.cy };
            x += extent.cx;
            height = (std::max)(height, static_cast<int>(extent.cy));
        }

        a.size.cx = x;
        a.size.cy = height;

        SelectObject(dc, old);
        ReleaseDC(control, dc);
    }

    int hit_link(const attribution& a, POINT pt)
    {
        for (size_t i = 0; i < a.segments.size(); ++i)
        {
            if (a.segments[i].url != nullptr && PtInRect(&a.segments[i].rect, pt))
                return static_cast<int>(i);
        }
        return -1;
    }

    POINT cursor_in(HWND control)
    {
        POINT pt = {};
        GetCursorPos(&pt);
        ScreenToClient(control, &pt);
        return pt;
    }

    LRESULT CALLBACK attribution_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,
        UINT_PTR id, DWORD_PTR data)
    {
        auto* a = reinterpret_cast<attribution*>(data);

        switch (msg)
        {
        case WM_ERASEBKGND:
            return TRUE; // transparent: the tab's own background shows through

        case WM_NCHITTEST:
            return HTCLIENT; // a static control lets clicks through otherwise

        case WM_PAINT:
        {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(hwnd, &ps);

            const HFONT font = reinterpret_cast<HFONT>(SendMessageW(hwnd, WM_GETFONT, 0, 0));
            const HGDIOBJ plain = font != nullptr ? font : GetStockObject(DEFAULT_GUI_FONT);

            SetBkMode(dc, TRANSPARENT);

            for (const segment& s : a->segments)
            {
                const bool link = s.url != nullptr;
                SelectObject(dc, link && a->underlined != nullptr ? a->underlined : plain);
                SetTextColor(dc, link ? a->linkColor : a->textColor);
                TextOutW(dc, s.rect.left, s.rect.top, s.text.c_str(), static_cast<int>(s.text.size()));
            }

            EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_SETCURSOR:
            if (hit_link(*a, cursor_in(hwnd)) >= 0)
            {
                SetCursor(LoadCursorW(nullptr, IDC_HAND));
                return TRUE;
            }
            break;

        case WM_LBUTTONUP:
        {
            const int index = hit_link(*a, cursor_in(hwnd));
            if (index >= 0)
                ShellExecuteW(hwnd, L"open", a->segments[static_cast<size_t>(index)].url,
                    nullptr, nullptr, SW_SHOWNORMAL);
            return 0;
        }

        case WM_NCDESTROY:
            RemoveWindowSubclass(hwnd, attribution_proc, id);
            if (a->underlined != nullptr)
                DeleteObject(a->underlined);
            delete a;
            break;

        default:
            break;
        }

        return DefSubclassProc(hwnd, msg, wp, lp);
    }

    // The window's text and background colours: the user interface's, else the
    // (dark mode aware) system ones.
    void ui_colors(COLORREF& text, COLORREF& background)
    {
        const utag_theme theme = utag_get_theme();

        if (theme.valid)
        {
            text = theme.text;
            background = theme.background;
            return;
        }

        try
        {
            const ui_config_manager::ptr config = ui_config_manager::get();
            text = config->getSysColor(COLOR_WINDOWTEXT);
            background = config->getSysColor(COLOR_WINDOW);
        }
        catch (...)
        {
            text = GetSysColor(COLOR_WINDOWTEXT);
            background = GetSysColor(COLOR_WINDOW);
        }
    }
}

void utag_attribution_attach(HWND pane, int paneIndex)
{
    if (pane == nullptr || GetDlgItem(pane, kIdAttribution) != nullptr)
        return;

    const wchar_t* title = utag_search_pane_title(paneIndex);

    auto* a = new attribution;

    if (wcscmp(title, L"All") == 0)
    {
        add_plain(*a, L"Sources: ");

        for (size_t i = 0; i < _countof(kDirectories); ++i)
        {
            if (i > 0)
                add_plain(*a, L"  \u00B7  ");
            add_link(*a, kDirectories[i]);
        }
    }
    else
    {
        const directory* found = nullptr;
        for (const directory& d : kDirectories)
        {
            if (wcscmp(title, d.title) == 0)
                found = &d;
        }

        if (found == nullptr)
        {
            delete a;
            return;
        }

        add_plain(*a, L"Data from ");
        add_link(*a, *found);
    }

    const HWND control = CreateWindowExW(
        WS_EX_TRANSPARENT, L"Static", L"",
        WS_CHILD | WS_VISIBLE | SS_NOTIFY,
        0, 0, 10, 10, pane,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdAttribution)),
        core_api::get_my_instance(), nullptr);

    if (control == nullptr)
    {
        delete a;
        return;
    }

    // The tab's font (the user interface's, when there is one).
    const HFONT font = reinterpret_cast<HFONT>(SendMessageW(pane, WM_GETFONT, 0, 0));
    if (font != nullptr)
    {
        SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(font), FALSE);

        LOGFONTW lf = {};
        if (GetObjectW(font, sizeof(lf), &lf) != 0)
        {
            lf.lfUnderline = TRUE;
            a->underlined = CreateFontIndirectW(&lf);
        }
    }

    COLORREF text = 0;
    COLORREF background = 0;
    ui_colors(text, background);

    const bool dark = utag_theme_detail::luminance(background) < 128;
    a->textColor = utag_theme_detail::blend(background, text, 70); // a little muted
    a->linkColor = dark ? RGB(120, 170, 255) : RGB(0, 92, 197);

    measure(control, *a);

    if (!SetWindowSubclass(control, attribution_proc, kSubclassId, reinterpret_cast<DWORD_PTR>(a)))
    {
        DestroyWindow(control);
        delete a;
        return;
    }
}

// At the bottom-right, in line with the buttons of the bottom row; hidden when it would
// run into them.
void utag_attribution_place(HWND pane)
{
    const HWND control = pane != nullptr ? GetDlgItem(pane, kIdAttribution) : nullptr;
    if (control == nullptr)
        return;

    DWORD_PTR data = 0;
    if (!GetWindowSubclass(control, attribution_proc, kSubclassId, &data) || data == 0)
        return;

    const auto* a = reinterpret_cast<const attribution*>(data);

    RECT client = {};
    GetClientRect(pane, &client);

    // As designed, the bottom row's buttons are 14 dialog units high and end 6 units above
    // the bottom: their centre is 13 units up. The right margin is 8 units. A host that takes
    // that padding away says so ("utag_pad_right", "utag_pad_bottom", in pixels).
    RECT units = { 8, 0, 0, 13 };
    MapDialogRect(pane, &units);

    const int padRight = static_cast<int>(reinterpret_cast<INT_PTR>(GetPropW(pane, L"utag_pad_right")));
    const int padBottom = static_cast<int>(reinterpret_cast<INT_PTR>(GetPropW(pane, L"utag_pad_bottom")));

    const int width = a->size.cx;
    const int height = a->size.cy;
    const int rightMargin = (std::max)(0, static_cast<int>(units.left) - padRight);
    const int bottomMargin = (std::max)(0, static_cast<int>(units.bottom) - padBottom);
    const int left = client.right - rightMargin - width;

    // The line is centred on the bottom row of buttons as they are (they are taller with a
    // large font); the designed place is used when the pane has none.
    int centre = client.bottom - bottomMargin;
    int lowest = -1;

    for (HWND child = GetWindow(pane, GW_CHILD); child != nullptr; child = GetWindow(child, GW_HWNDNEXT))
    {
        wchar_t cls[16] = {};
        GetClassNameW(child, cls, _countof(cls));

        if (child == control || !IsWindowVisible(child) || _wcsicmp(cls, L"Button") != 0)
            continue;

        RECT rect = {};
        GetWindowRect(child, &rect);
        MapWindowPoints(nullptr, pane, reinterpret_cast<POINT*>(&rect), 2);

        // The lowest button, in the lower half of the pane.
        if (rect.top > client.bottom / 2 && rect.bottom > lowest)
        {
            lowest = static_cast<int>(rect.bottom);
            centre = static_cast<int>((rect.top + rect.bottom) / 2);
        }
    }

    const int top = centre - height / 2;

    // Room: nothing else on this row may reach into the text.
    bool fits = left > 0;

    for (HWND child = GetWindow(pane, GW_CHILD); fits && child != nullptr;
        child = GetWindow(child, GW_HWNDNEXT))
    {
        if (child == control || !IsWindowVisible(child))
            continue;

        RECT rect = {};
        GetWindowRect(child, &rect);
        MapWindowPoints(nullptr, pane, reinterpret_cast<POINT*>(&rect), 2);

        const bool sameRow = rect.top < top + height && rect.bottom > top;
        if (sameRow && rect.right + units.left / 2 > left)
            fits = false;
    }

    if (!fits)
    {
        ShowWindow(control, SW_HIDE);
        return;
    }

    SetWindowPos(control, nullptr, left, top, width, height,
        SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    InvalidateRect(control, nullptr, FALSE);
}

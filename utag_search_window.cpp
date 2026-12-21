#include "utag_ui.h"
#include "utag_theme.h"

#include <commctrl.h>
#include <algorithm>
#include <vector>

// -----------------------------------------------------------------------------
// File > Utag Input > Search Directories...
//
// The one window for finding stations. It has a tab for each way of searching:
//
//   All            every directory at once, one combined list
//   Radio Browser  top lists, tags, countries, languages, codecs, search
//   TuneIn         categories, genres, location, presets, search, recommendations
//   Icecast        the Icecast directory, filtered locally
//   RCAST          the RCAST directory, searched server-side
//   Live365        the Live365 directory, by name or genre
//   radio.net      the radio.net directory, by name or keyword
//   Web            a web browser (WebView2): right-click a station to create a utag
//
// Each tab is a child dialog (a "pane", created by a factory in the file that
// implements it) and is created the first time its tab is opened, so nothing is
// downloaded until you ask for it. The window itself only owns the tab strip and the
// keyboard: Enter and Esc are handed to the visible pane (Esc, or the title bar X, closes it).
//
// The window can be resized. The panes are dialogs laid out for a fixed size, so
// each one is re-laid out generically: lists grow with the window, edit boxes and
// labels grow in width, rows of buttons and the status line follow the bottom edge
// and a button at the right of the search row follows the right edge.
// -----------------------------------------------------------------------------

namespace
{
    constexpr int kIdSearchTabs = 1701;

    // Layout, in dialog units: 8 margin, 14 tab strip, then the pane (there is no Close button).
    constexpr int kMargin = 4;      // the window's border around the tabs and the pane
    constexpr int kTabTop = 4;
    constexpr int kTabHeight = 14;
    constexpr int kPaneTop = 20;
    constexpr int kWindowWidth = kMargin + kUtagPaneWidth + kMargin;
    constexpr int kWindowHeight = kPaneTop + kUtagPaneHeight + kMargin;

    enum pane_index
    {
        pane_all = 0,
        pane_radio_browser,
        pane_tunein,
        pane_icecast,
        pane_rcast,
        pane_live365,
        pane_radionet,
        pane_web,
        pane_count
    };

    struct pane_def
    {
        const wchar_t* title;
        HWND(*create)(HWND parent);
    };

    const pane_def kPanes[pane_count] =
    {
        { L"All", utag_create_search_all_pane },
        { L"Radio Browser", utag_create_radio_browse_pane },
        { L"TuneIn", utag_create_tunein_pane },
        { L"Icecast", utag_create_icecast_pane },
        { L"RCAST", utag_create_rcast_pane },
        { L"Live365", utag_create_live365_pane },
        { L"radio.net", utag_create_radionet_pane },
        { L"Web", utag_create_web_pane },
    };

    // How a control of a pane follows the pane's size.
    enum class follow
    {
        none,
        grow_both,        // lists: wider and taller
        grow_width,       // search box, labels: wider
        move_bottom,      // buttons and labels on the bottom row: down
        move_bottom_grow, // the status line: down and wider
        move_right        // a button right of the search box: right
    };

    struct pane_child
    {
        HWND hwnd = nullptr;
        RECT rect = {}; // in the pane's client area, at the pane's original size
        follow how = follow::none;
    };

    // The window is modeless: state lives on the heap, freed in WM_NCDESTROY.
    struct search_state
    {
        fb2k::CCoreDarkModeHooks darkHooks;
        HWND tab = nullptr;
        HWND panes[pane_count] = {};
        int current = -1;

        RECT paneArea = {}; // client pixels; follows the window size

        // Window metrics at its first layout, to keep the same spacing when resized.
        int marginX = 0;
        int tabTop = 0;
        int tabHeight = 0;
        int paneTop = 0;
        int paneBottomGap = 0;  // from the pane area's bottom to the window's bottom
        SIZE minimum = {};      // smallest window size (the size it opens at)

        // The room every pane's design leaves around its controls (left, right and under the
        // bottom row). The window already has its own border, so a pane's controls go to
        // the edge of the pane area and the two do not add up to a wide empty frame.
        struct pane_pad
        {
            int left = 0;
            int right = 0;
            int bottom = 0;
        };

        pane_pad pad[pane_count];
        bool shifted[pane_count] = {}; // the controls that keep their place were moved by the padding

        // The layout of each pane, captured when it is created.
        SIZE original[pane_count] = {};
        std::vector<pane_child> children[pane_count];
    };

    HWND g_searchWnd = nullptr; // the one open window, if any

    // Remembers each control of a pane and how it should follow the pane's size. The
    // rules go by control class and by where the control sits in the pane as designed.
    void capture_pane_layout(HWND pane, search_state& state, int index)
    {
        RECT client = {};
        GetClientRect(pane, &client);

        state.original[index].cx = client.right;
        state.original[index].cy = client.bottom;
        state.children[index].clear();
        state.pad[index] = search_state::pane_pad();
        state.shifted[index] = false;

        // A pane that lays out its own controls (the Web tab) is left alone.
        if (GetPropW(pane, L"utag_own_layout") != nullptr)
            return;

        // What is a "search row" control and what a "status line / button" control is decided
        // by where it sits against the result list: above it, or below it. (Fixed fractions of
        // the pane's height do not do: with a large font or a high DPI scale the rows under
        // the list are taller, the status line rises above the 80% line, is no longer
        // taken for a bottom control, stays put when the window grows and ends up under the
        // list.) Without a list the fractions are used.
        int topBand = client.bottom * 30 / 100;    // search row
        int bottomBand = client.bottom * 80 / 100; // status line and buttons
        const int rightEdge = client.right - 20;   // spans to the right margin

        for (HWND child = GetWindow(pane, GW_CHILD); child != nullptr;
            child = GetWindow(child, GW_HWNDNEXT))
        {
            wchar_t cls[32] = {};
            GetClassNameW(child, cls, _countof(cls));

            if (_wcsicmp(cls, L"ListBox") != 0 && _wcsicmp(cls, L"SysListView32") != 0)
                continue;

            RECT list = {};
            GetWindowRect(child, &list);
            MapWindowPoints(nullptr, pane, reinterpret_cast<POINT*>(&list), 2);

            topBand = list.top;
            bottomBand = list.bottom;
            break;
        }

        for (HWND child = GetWindow(pane, GW_CHILD); child != nullptr;
            child = GetWindow(child, GW_HWNDNEXT))
        {
            pane_child info;
            info.hwnd = child;

            GetWindowRect(child, &info.rect);
            MapWindowPoints(nullptr, pane, reinterpret_cast<POINT*>(&info.rect), 2);

            wchar_t cls[32] = {};
            GetClassNameW(child, cls, _countof(cls));

            const bool atBottom = info.rect.top >= bottomBand;
            const bool atTop = info.rect.top < topBand;
            const bool toRightEdge = info.rect.right >= rightEdge;

            if (_wcsicmp(cls, L"ListBox") == 0 || _wcsicmp(cls, L"SysListView32") == 0)
            {
                info.how = follow::grow_both;
            }
            else if (_wcsicmp(cls, L"Button") == 0)
            {
                if (atBottom)
                    info.how = follow::move_bottom;
                else if (atTop && info.rect.left > client.right / 2 &&
                    ((GetWindowLongW(child, GWL_STYLE) & BS_TYPEMASK) == BS_PUSHBUTTON ||
                        (GetWindowLongW(child, GWL_STYLE) & BS_TYPEMASK) == BS_DEFPUSHBUTTON))
                    info.how = follow::move_right;
            }
            else if (_wcsicmp(cls, L"ComboBox") == 0)
            {
                // A drop-down box right of the search box (Live365 genres) keeps its
                // size and follows the right edge; the search box grows up to it.
                if (atTop && info.rect.left > client.right / 2)
                    info.how = follow::move_right;
            }
            else if (_wcsicmp(cls, L"Edit") == 0 || _wcsicmp(cls, L"Static") == 0)
            {
                if (atBottom)
                    info.how = toRightEdge ? follow::move_bottom_grow : follow::move_bottom;
                else if (toRightEdge ||
                    (atTop && _wcsicmp(cls, L"Edit") == 0 &&
                        (info.rect.right - info.rect.left) * 100 >= client.right * 60))
                    info.how = follow::grow_width; // a search box, not a small filter box
            }

            state.children[index].push_back(info);
        }

        // The padding of the design: the room left of the leftmost control, right of the
        // rightmost one and under the lowest one.
        bool any = false;
        LONG minLeft = client.right, maxRight = 0, maxBottom = 0;

        for (const pane_child& c : state.children[index])
        {
            if (c.rect.right <= c.rect.left || c.rect.bottom <= c.rect.top)
                continue;

            any = true;
            minLeft = (std::min)(minLeft, c.rect.left);
            maxRight = (std::max)(maxRight, c.rect.right);
            maxBottom = (std::max)(maxBottom, c.rect.bottom);
        }

        if (any)
        {
            state.pad[index].left = (std::max)(0, static_cast<int>(minLeft));
            state.pad[index].right = (std::max)(0, static_cast<int>(client.right - maxRight));
            state.pad[index].bottom = (std::max)(0, static_cast<int>(client.bottom - maxBottom));
        }

        // The attribution line (utag_attribution_place) sits at the same edges.
        SetPropW(pane, L"utag_pad_right", reinterpret_cast<HANDLE>(static_cast<INT_PTR>(state.pad[index].right)));
        SetPropW(pane, L"utag_pad_bottom", reinterpret_cast<HANDLE>(static_cast<INT_PTR>(state.pad[index].bottom)));
    }

    // Sizes a pane to the current pane area and re-lays out its controls.
    void place_pane(search_state& state, int index)
    {
        const HWND pane = state.panes[index];
        if (pane == nullptr)
            return;

        const int width = state.paneArea.right - state.paneArea.left;
        const int height = state.paneArea.bottom - state.paneArea.top;

        SetWindowPos(pane, HWND_TOP, state.paneArea.left, state.paneArea.top, width, height,
            SWP_NOACTIVATE);

        // The pane's design padding is taken away: the controls reach the edges of the area.
        const search_state::pane_pad& pad = state.pad[index];

        const int dx = width - state.original[index].cx + pad.left + pad.right;
        const int dy = height - state.original[index].cy + pad.bottom;

        for (const pane_child& c : state.children[index])
        {
            int x = c.rect.left - pad.left;
            int y = c.rect.top;
            int w = c.rect.right - c.rect.left;
            int h = c.rect.bottom - c.rect.top;

            switch (c.how)
            {
            case follow::grow_both:        w += dx; h += dy; break;
            case follow::grow_width:       w += dx; break;
            case follow::move_bottom:      y += dy; break;
            case follow::move_bottom_grow: y += dy; w += dx; break;
            case follow::move_right:       x += dx; break;
            case follow::none:
            {
                // Keeps its place (a pane may have moved it), only the padding is taken
                // away, once.
                if (!state.shifted[index] && pad.left > 0)
                {
                    RECT now = {};
                    GetWindowRect(c.hwnd, &now);
                    POINT corner = { now.left, now.top };
                    ScreenToClient(pane, &corner);

                    SetWindowPos(c.hwnd, nullptr, corner.x - pad.left, corner.y, 0, 0,
                        SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOSIZE);
                }
                continue;
            }
            }

            UINT flags = SWP_NOZORDER | SWP_NOACTIVATE;
            if (c.how == follow::move_bottom || c.how == follow::move_right)
                flags |= SWP_NOSIZE; // moved only; see the drop-down box note above

            SetWindowPos(c.hwnd, nullptr, x, y, (std::max)(w, 1), (std::max)(h, 1), flags);
        }

        state.shifted[index] = true;

        utag_attribution_place(pane);
    }

    // Lays the window out for its current client size.
    void layout_window(HWND dlg, search_state& state)
    {
        RECT client = {};
        GetClientRect(dlg, &client);

        const int width = client.right - client.left;
        const int height = client.bottom - client.top;

        if (state.tab != nullptr)
        {
            SetWindowPos(state.tab, nullptr, state.marginX, state.tabTop,
                (std::max)(width - 2 * state.marginX, 1), state.tabHeight,
                SWP_NOZORDER | SWP_NOACTIVATE);
        }

        state.paneArea.left = state.marginX;
        state.paneArea.top = state.paneTop;
        state.paneArea.right = (std::max)(width - state.marginX, state.marginX + 1);
        state.paneArea.bottom = (std::max)(height - state.paneBottomGap, state.paneTop + 1);

        // Only the pane that is showing is placed now; the others are placed when shown.
        if (state.current >= 0)
            place_pane(state, state.current);

        InvalidateRect(dlg, nullptr, TRUE);
    }

    // The tab strip is made at run time: an in-memory dialog template only takes
    // control classes by atom, and the tab control has none.
    void create_tabs(HWND dlg, search_state& state)
    {
        INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_TAB_CLASSES };
        InitCommonControlsEx(&icc);

        RECT tabRect = { kMargin, kTabTop, kMargin + kUtagPaneWidth, kTabTop + kTabHeight };
        MapDialogRect(dlg, &tabRect);

        state.paneArea = { kMargin, kPaneTop, kMargin + kUtagPaneWidth, kPaneTop + kUtagPaneHeight };
        MapDialogRect(dlg, &state.paneArea);

        state.tab = CreateWindowExW(
            0, WC_TABCONTROLW, L"",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | TCS_TABS,
            tabRect.left, tabRect.top,
            tabRect.right - tabRect.left, tabRect.bottom - tabRect.top,
            dlg,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdSearchTabs)),
            core_api::get_my_instance(), nullptr);

        if (state.tab == nullptr)
            return;

        SendMessageW(state.tab, WM_SETFONT,
            SendMessageW(dlg, WM_GETFONT, 0, 0), TRUE);

        for (int i = 0; i < pane_count; ++i)
        {
            TCITEMW item = {};
            item.mask = TCIF_TEXT;
            item.pszText = const_cast<wchar_t*>(kPanes[i].title);
            SendMessageW(state.tab, TCM_INSERTITEMW, i, reinterpret_cast<LPARAM>(&item));
        }

        // The tab strip must be tall enough for the tab names in the user interface's font
        // (a large font or a high DPI scale): the window grows by what it needs.
        utag_theme_apply_font(state.tab, utag_get_theme());

        {
            RECT tab = {};
            GetWindowRect(state.tab, &tab);
            MapWindowPoints(nullptr, dlg, reinterpret_cast<POINT*>(&tab), 2);

            const int current = tab.bottom - tab.top;
            const int needed = utag_theme_tab_strip_height(state.tab, current);

            if (needed > current)
            {
                const int extra = needed - current;

                SetWindowPos(state.tab, nullptr, tab.left, tab.top, tab.right - tab.left, needed,
                    SWP_NOZORDER | SWP_NOACTIVATE);

                state.paneArea.top += extra;
                state.paneArea.bottom += extra;

                RECT window = {};
                GetWindowRect(dlg, &window);
                SetWindowPos(dlg, nullptr, 0, 0, window.right - window.left, window.bottom - window.top + extra,
                    SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
            }
        }

        // First in tab order.
        SetWindowPos(state.tab, HWND_TOP, 0, 0, 0, 0,
            SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }

    // Shows a pane, creating it the first time.
    void select_pane(HWND dlg, search_state& state, int index)
    {
        if (index < 0 || index >= pane_count || index == state.current)
            return;

        HWND pane = state.panes[index];

        if (pane == nullptr)
        {
            pane = kPanes[index].create(dlg);

            if (pane == nullptr)
            {
                // Could not be made: stay on the tab that was showing.
                if (state.tab != nullptr && state.current >= 0)
                    TabCtrl_SetCurSel(state.tab, state.current);
                return;
            }

            state.panes[index] = pane;
            capture_pane_layout(pane, state, index);
            utag_attribution_attach(pane, index); // after the capture: it places itself
        }

        // Panes hidden while the window was resized catch up when they are shown.
        place_pane(state, index);

        if (state.current >= 0 && state.panes[state.current] != nullptr)
            ShowWindow(state.panes[state.current], SW_HIDE);

        state.current = index;

        if (state.tab != nullptr)
            TabCtrl_SetCurSel(state.tab, index);

        ShowWindow(pane, SW_SHOW);

        // Keyboard focus to the pane's first control (its search box).
        const HWND first = GetNextDlgTabItem(pane, nullptr, FALSE);
        if (first != nullptr)
            SetFocus(first);
    }

    // Applies the size the window had when it was last closed: never below the default
    // size, never larger than the work area of the monitor it opens on, and kept centred
    // on where the default-sized window opened.
    void restore_window_size(HWND dlg, const search_state& state)
    {
        const int savedWidth = g_cfg_search_width;
        const int savedHeight = g_cfg_search_height;
        if (savedWidth <= 0 || savedHeight <= 0)
            return;

        RECT window = {};
        GetWindowRect(dlg, &window);

        MONITORINFO monitor = { sizeof(monitor) };
        if (!GetMonitorInfoW(MonitorFromWindow(dlg, MONITOR_DEFAULTTONEAREST), &monitor))
            return;

        const int workWidth = monitor.rcWork.right - monitor.rcWork.left;
        const int workHeight = monitor.rcWork.bottom - monitor.rcWork.top;

        const int width = (std::min)((std::max)(savedWidth, static_cast<int>(state.minimum.cx)), workWidth);
        const int height = (std::min)((std::max)(savedHeight, static_cast<int>(state.minimum.cy)), workHeight);

        const int centreX = (window.left + window.right) / 2;
        const int centreY = (window.top + window.bottom) / 2;

        int x = centreX - width / 2;
        int y = centreY - height / 2;

        // (int and LONG must not be mixed in std::min / std::max.)
        const int workLeft = static_cast<int>(monitor.rcWork.left);
        const int workTop = static_cast<int>(monitor.rcWork.top);
        const int workRight = static_cast<int>(monitor.rcWork.right);
        const int workBottom = static_cast<int>(monitor.rcWork.bottom);

        x = (std::max)(workLeft, (std::min)(x, workRight - width));
        y = (std::max)(workTop, (std::min)(y, workBottom - height));

        SetWindowPos(dlg, nullptr, x, y, width, height, SWP_NOZORDER | SWP_NOACTIVATE);
    }

    // Stores the window's size (the normal size, also when it is maximized now).
    void save_window_size(HWND dlg)
    {
        WINDOWPLACEMENT placement = { sizeof(placement) };
        if (!GetWindowPlacement(dlg, &placement))
            return;

        const int width = placement.rcNormalPosition.right - placement.rcNormalPosition.left;
        const int height = placement.rcNormalPosition.bottom - placement.rcNormalPosition.top;

        if (width > 0 && height > 0)
        {
            g_cfg_search_width = width;
            g_cfg_search_height = height;
        }

        // Closed while minimized: it would restore to maximized if it was before.
        const bool maximized = placement.showCmd == SW_SHOWMAXIMIZED ||
            (placement.showCmd == SW_SHOWMINIMIZED && (placement.flags & WPF_RESTORETOMAXIMIZED) != 0);

        g_cfg_search_maximized = maximized ? 1 : 0;
    }

    INT_PTR CALLBACK search_window_proc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
    {
        auto* state = reinterpret_cast<search_state*>(GetWindowLongPtrW(dlg, DWLP_USER));

        switch (msg)
        {
        case WM_INITDIALOG:
        {
            state = reinterpret_cast<search_state*>(lp);
            SetWindowLongPtrW(dlg, DWLP_USER, lp);

            create_tabs(dlg, *state);

            {
                // Spacing to keep when the window is resized.
                RECT client = {};
                GetClientRect(dlg, &client);

                RECT tab = {};
                GetWindowRect(state->tab, &tab);
                MapWindowPoints(nullptr, dlg, reinterpret_cast<POINT*>(&tab), 2);

                state->marginX = state->paneArea.left;
                state->tabTop = tab.top;
                state->tabHeight = tab.bottom - tab.top;
                state->paneTop = state->paneArea.top;
                state->paneBottomGap = client.bottom - state->paneArea.bottom;

                RECT window = {};
                GetWindowRect(dlg, &window);
                state->minimum.cx = window.right - window.left;
                state->minimum.cy = window.bottom - window.top;

                restore_window_size(dlg, *state);
            }

            // The hooks first, while only the tab strip exists: each pane
            // adds the hooks to its own controls.
            state->darkHooks.AddDialogWithControls(dlg);
            utag_theme_apply_font_to_dialog(dlg, utag_get_theme()); // the UI's font

            modeless_dialog_manager::g_add(dlg); // Tab / Enter / Esc keys

            select_pane(dlg, *state, pane_all);
            return FALSE; // focus set by select_pane
        }

        case WM_COMMAND:
        {
            if (state == nullptr)
                break;

            const int id = LOWORD(wp);

            // Enter and Esc arrive here (the dialog manager sends them to the top-level
            // window); the visible pane decides what they mean for it.
            if (id == IDOK || id == IDCANCEL)
            {
                const HWND pane = state->current >= 0 ? state->panes[state->current] : nullptr;

                if (pane != nullptr)
                    SendMessageW(pane, WM_COMMAND, MAKEWPARAM(id, 0), 0);
                else if (id == IDCANCEL)
                    DestroyWindow(dlg);

                return TRUE;
            }

            break;
        }

        case WM_NOTIFY:
        {
            if (state == nullptr)
                break;

            const NMHDR* header = reinterpret_cast<const NMHDR*>(lp);
            if (header != nullptr && header->hwndFrom == state->tab &&
                header->code == TCN_SELCHANGE)
            {
                select_pane(dlg, *state, TabCtrl_GetCurSel(state->tab));
                return TRUE;
            }
            break;
        }

        case WM_SIZE:
            if (state != nullptr && wp != SIZE_MINIMIZED && state->marginX != 0)
                layout_window(dlg, *state);
            return TRUE;

        case WM_GETMINMAXINFO:
            if (state != nullptr && state->minimum.cx > 0)
            {
                auto* info = reinterpret_cast<MINMAXINFO*>(lp);
                info->ptMinTrackSize.x = state->minimum.cx;
                info->ptMinTrackSize.y = state->minimum.cy;
            }
            return TRUE;

        case WM_CLOSE:
            DestroyWindow(dlg);
            return TRUE;

        case WM_DESTROY:
            save_window_size(dlg); // remembered for the next time
            break;

        case WM_NCDESTROY:
            modeless_dialog_manager::g_remove(dlg);
            SetWindowLongPtrW(dlg, DWLP_USER, 0);

            if (g_searchWnd == dlg)
                g_searchWnd = nullptr;

            delete state;
            break;

        default:
            break;
        }

        return FALSE;
    }
}

HWND utag_search_window_handle()
{
    if (g_searchWnd != nullptr && IsWindow(g_searchWnd) &&
        IsWindowVisible(g_searchWnd) && !IsIconic(g_searchWnd))
        return g_searchWnd;

    return nullptr;
}

int utag_search_pane_count()
{
    return pane_count;
}

const wchar_t* utag_search_pane_title(int index)
{
    return (index >= 0 && index < pane_count) ? kPanes[index].title : L"";
}

HWND utag_search_pane_create(int index, HWND parent)
{
    return (index >= 0 && index < pane_count) ? kPanes[index].create(parent) : nullptr;
}

bool utag_pane_in_panel(HWND pane)
{
    const HWND parent = pane != nullptr ? GetParent(pane) : nullptr;
    return parent != nullptr && GetPropW(parent, kUtagPanelHostProp) != nullptr;
}

namespace
{
    cfg_string& columns_cfg(bool panel, utag_pane_columns which)
    {
        switch (which)
        {
        case utag_pane_columns::all:
            return panel ? g_cfg_panel_all_columns : g_cfg_search_all_columns;
        case utag_pane_columns::radio_browser:
            return panel ? g_cfg_panel_rbb_columns : g_cfg_rbb_columns;
        case utag_pane_columns::tunein:
            return panel ? g_cfg_panel_tunein_columns : g_cfg_tunein_columns;
        case utag_pane_columns::icecast:
            return panel ? g_cfg_panel_icecast_columns : g_cfg_icecast_columns;
        case utag_pane_columns::live365:
            return panel ? g_cfg_panel_live365_columns : g_cfg_live365_columns;
        case utag_pane_columns::radio_net:
            return panel ? g_cfg_panel_radionet_columns : g_cfg_radionet_columns;
        case utag_pane_columns::rcast:
        default:
            return panel ? g_cfg_panel_rcast_columns : g_cfg_rcast_columns;
        }
    }
}

const char* utag_pane_columns_load(HWND pane, utag_pane_columns which)
{
    if (utag_pane_in_panel(pane))
    {
        const char* own = columns_cfg(true, which).get_ptr();
        if (own != nullptr && *own != 0)
            return own;
    }

    return columns_cfg(false, which).get_ptr(); // the window's (the panel's first start)
}

void utag_pane_columns_save(HWND pane, utag_pane_columns which, const char* widths)
{
    columns_cfg(utag_pane_in_panel(pane), which).set_string(widths);
}

int utag_pane_services_load(HWND pane)
{
    if (utag_pane_in_panel(pane))
    {
        const int own = static_cast<int>(g_cfg_panel_search_all_services);
        if (own >= 0)
            return own;
    }

    return static_cast<int>(g_cfg_search_all_services);
}

void utag_pane_services_save(HWND pane, int services)
{
    if (utag_pane_in_panel(pane))
        g_cfg_panel_search_all_services = services;
    else
        g_cfg_search_all_services = services;
}

void utag_search_window_close(HWND pane)
{
    // Inside the Search panel there is nothing to close (see kUtagPanelHostProp).
    const HWND parent = GetParent(pane);
    if (parent != nullptr && GetPropW(parent, kUtagPanelHostProp) != nullptr)
        return;

    const HWND root = GetAncestor(pane, GA_ROOT);
    if (root != nullptr)
        PostMessageW(root, WM_CLOSE, 0, 0);
}

// Opens the (modeless) window, or brings the open one to the front.
void utag_open_search(HWND owner)
{
    if (g_searchWnd != nullptr && IsWindow(g_searchWnd))
    {
        ShowWindow(g_searchWnd, SW_RESTORE);
        SetForegroundWindow(g_searchWnd);
        return;
    }

    constexpr WORD kButton = 0x0080;

    dialog_template t;
    // Resizable: a sizing frame, maximize and minimize boxes. DS_MODALFRAME (WS_EX_DLGMODALFRAME)
    // is what leaves the application icon out of the title bar.
    t.begin(WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_THICKFRAME | WS_MAXIMIZEBOX |
        WS_MINIMIZEBOX | DS_MODALFRAME | DS_CENTER,
        0, 0, kWindowWidth, kWindowHeight, L"Search Directories", L"Segoe UI", 8);

    // Gives the dialog manager a default button, so Enter is reported to this window
    // (and passed on to the visible pane). It has no size and is never shown.
    t.item(kButton, BS_DEFPUSHBUTTON, 0, 0, 0, 0, IDOK, L"");


    auto* state = new search_state;
    const HWND dlg = CreateDialogIndirectParamW(
        core_api::get_my_instance(), t.data(), owner,
        search_window_proc, reinterpret_cast<LPARAM>(state));

    if (dlg == nullptr)
    {
        delete state;
        return;
    }

    g_searchWnd = dlg;
    ShowWindow(dlg, g_cfg_search_maximized != 0 ? SW_SHOWMAXIMIZED : SW_SHOW);
    SetForegroundWindow(dlg);
}

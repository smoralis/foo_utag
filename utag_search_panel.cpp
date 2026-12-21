#include "utag_ui.h"
#include "utag_theme.h"

#include <commctrl.h>
#include <algorithm>
#include <vector>

#if defined(__has_include) && !defined(UTAG_NO_CUI_SDK) && defined(UTAG_HAVE_CUI_SDK)
// window.h is not self-contained; the SDK's umbrella header brings in everything in order.
#if __has_include("columns_ui-sdk/ui_extension.h")
#include "columns_ui-sdk/ui_extension.h"
#define UTAG_HAVE_CUI_PANEL 1
#endif
#endif

// -----------------------------------------------------------------------------
// The "Search Directories" window as a panel.
//
//   Default UI   : the element "Utag Search Directories" (Layout > Edit layout >
//                  Add new element > Utility).
//   Columns UI   : the panel "Utag Search Directories" (Panels category). Only
//                  built when the Columns UI SDK headers are found (UTAG_HAVE_CUI_PANEL).
//
// Both are thin wrappers around one host window made here: a tab strip with a tab for
// each way of searching (the same tabs as File > Utag Input > Search Directories...,
// taken from utag_search_window.cpp) and the visible pane below it. The panes are the
// same child dialogs the window uses; each one is created the first time its tab is
// opened, so nothing is downloaded until you ask for it.
//
// What differs from the window: there is no Close button (the panel is closed by the
// layout, not by the pane), the panel takes whatever size the layout gives it, Esc and
// Enter still go to the visible pane, and the colours and font of the user interface
// are applied again when they change (the panes are rebuilt, so their results are
// cleared; the Icecast directory stays cached).
//
// The selected tab is saved in the layout.
// -----------------------------------------------------------------------------

namespace
{
    constexpr int kIdPanelTabs = 1801;
    constexpr UINT_PTR kTimerTheme = 1;
    constexpr UINT kMsgThemeChanged = WM_APP + 41;

    // The panel is built while the user interface is still starting up. Then the main
    // window and the interface's colours and font may not be available yet, and the
    // first tab would be made without them (default font and colours), while the tabs
    // made later get them. So shortly after the panel is created, and again a little
    // later, the theme is asked for again; if it differs from the one the panes were
    // made with, the panes are made again. The check is posted first, then repeated
    // by timer, as how soon the interface is ready depends on the interface.
    constexpr UINT_PTR kTimerStartup = 2;
    constexpr UINT kMsgStartupCheck = WM_APP + 42;
    constexpr int kStartupChecks = 3;
    constexpr UINT kStartupCheckDelayMs = 700;

    // The panel's design size, in dialog units. It only matters until the user
    // interface sizes the window.
    constexpr int kPanelDefaultWidth = kUtagPaneWidth + 16;
    constexpr int kPanelDefaultHeight = kUtagPaneHeight + 24;
    constexpr int kTabHeightDlu = 14;

    // ---- Pane layout (the same rules as the Search window's)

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

    struct panel_state
    {
        fb2k::CCoreDarkModeHooks darkHooks;
        utag_theme theme; // keeps the list font alive while the panel uses it
        int startupChecksLeft = kStartupChecks;

        HWND tab = nullptr;
        std::vector<HWND> panes;
        std::vector<SIZE> original;
        std::vector<std::vector<pane_child>> children;

        int current = -1;
        int wanted = 0;      // the tab to show first
        int tabHeight = 0;   // pixels
        bool blockContextMenu = false; // Columns UI: keep its panel menu from opening
        RECT paneArea = {};  // client pixels
    };

    void capture_pane_layout(HWND pane, panel_state& state, int index)
    {
        RECT client = {};
        GetClientRect(pane, &client);

        state.original[index].cx = client.right;
        state.original[index].cy = client.bottom;
        state.children[index].clear();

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
                const LONG type = GetWindowLongW(child, GWL_STYLE) & BS_TYPEMASK;

                if (atBottom)
                    info.how = follow::move_bottom;
                else if (atTop && info.rect.left > client.right / 2 &&
                    (type == BS_PUSHBUTTON || type == BS_DEFPUSHBUTTON))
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
    }

    void place_pane(panel_state& state, int index)
    {
        const HWND pane = state.panes[index];
        if (pane == nullptr)
            return;

        const int width = (std::max)(static_cast<int>(state.paneArea.right - state.paneArea.left), 1);
        const int height = (std::max)(static_cast<int>(state.paneArea.bottom - state.paneArea.top), 1);

        SetWindowPos(pane, HWND_TOP, state.paneArea.left, state.paneArea.top, width, height,
            SWP_NOACTIVATE);

        const int dx = width - static_cast<int>(state.original[index].cx);
        const int dy = height - static_cast<int>(state.original[index].cy);

        for (const pane_child& c : state.children[index])
        {
            int x = c.rect.left;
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
            case follow::none:             continue;
            }

            UINT flags = SWP_NOZORDER | SWP_NOACTIVATE;
            if (c.how == follow::move_bottom || c.how == follow::move_right)
                flags |= SWP_NOSIZE; // moved only; see the drop-down box note above

            SetWindowPos(c.hwnd, nullptr, x, y, (std::max)(w, 1), (std::max)(h, 1), flags);
        }

        utag_attribution_place(pane);
    }

    // The tab strip across the top, the pane in the rest of the panel.
    void layout_panel(HWND host, panel_state& state)
    {
        RECT client = {};
        GetClientRect(host, &client);

        const int width = (std::max)(static_cast<int>(client.right), 1);
        const int height = (std::max)(static_cast<int>(client.bottom), 1);

        if (state.tab != nullptr)
            SetWindowPos(state.tab, nullptr, 0, 0, width, state.tabHeight,
                SWP_NOZORDER | SWP_NOACTIVATE);

        state.paneArea.left = 0;
        state.paneArea.top = state.tabHeight;
        state.paneArea.right = width;
        state.paneArea.bottom = (std::max)(height, state.tabHeight + 1);

        if (state.current >= 0)
            place_pane(state, state.current);
    }

    // The tab strip is made at run time: an in-memory dialog template only takes
    // control classes by atom, and the tab control has none.
    void create_tabs(HWND host, panel_state& state)
    {
        INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_TAB_CLASSES };
        InitCommonControlsEx(&icc);

        RECT tabRect = { 0, 0, 0, kTabHeightDlu };
        MapDialogRect(host, &tabRect);
        state.tabHeight = tabRect.bottom;

        state.tab = CreateWindowExW(
            0, WC_TABCONTROLW, L"",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | TCS_TABS,
            0, 0, 100, state.tabHeight,
            host,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdPanelTabs)),
            core_api::get_my_instance(), nullptr);

        if (state.tab == nullptr)
            return;

        SendMessageW(state.tab, WM_SETFONT, SendMessageW(host, WM_GETFONT, 0, 0), TRUE);

        const int count = utag_search_pane_count();
        for (int i = 0; i < count; ++i)
        {
            TCITEMW item = {};
            item.mask = TCIF_TEXT;
            item.pszText = const_cast<wchar_t*>(utag_search_pane_title(i));
            SendMessageW(state.tab, TCM_INSERTITEMW, i, reinterpret_cast<LPARAM>(&item));
        }

        // The tab strip must be tall enough for the tab names in the user interface's font
        // (a large font or a high DPI scale).
        utag_theme_apply_font(state.tab, utag_get_theme());
        state.tabHeight = utag_theme_tab_strip_height(state.tab, state.tabHeight);

        // First in tab order.
        SetWindowPos(state.tab, HWND_TOP, 0, 0, 0, 0,
            SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }

    // True when two themes would make the panes look the same.
    bool same_theme(const utag_theme& a, const utag_theme& b)
    {
        if (a.valid != b.valid)
            return false;
        if (!a.valid)
            return true;

        if (a.text != b.text || a.background != b.background ||
            a.hasSelection != b.hasSelection ||
            a.selectionText != b.selectionText ||
            a.selectionBackground != b.selectionBackground)
            return false;

        const HFONT fa = (a.font ? a.font->handle : nullptr);
        const HFONT fb = (b.font ? b.font->handle : nullptr);
        if ((fa == nullptr) != (fb == nullptr))
            return false;
        if (fa == nullptr)
            return true;

        LOGFONTW la = {};
        LOGFONTW lb = {};
        if (GetObjectW(fa, sizeof(la), &la) == 0 || GetObjectW(fb, sizeof(lb), &lb) == 0)
            return true; // cannot tell: leave the panes as they are

        return la.lfHeight == lb.lfHeight && la.lfWeight == lb.lfWeight &&
            la.lfItalic == lb.lfItalic && la.lfCharSet == lb.lfCharSet &&
            wcscmp(la.lfFaceName, lb.lfFaceName) == 0;
    }

    // The user interface's font for the panel's own controls (the tab strip). The panes
    // set the font of their controls themselves when they are created.
    void apply_host_font(HWND host, panel_state& state)
    {
        state.theme = utag_get_theme();

        if (!state.theme.valid || !state.theme.font || state.theme.font->handle == nullptr)
            return;

        const WPARAM font = reinterpret_cast<WPARAM>(state.theme.font->handle);
        SendMessageW(host, WM_SETFONT, font, FALSE);
        if (state.tab != nullptr)
            SendMessageW(state.tab, WM_SETFONT, font, TRUE);
    }

    // Shows a pane, creating it the first time. `focus`: move the keyboard focus into it
    // (when the user picked the tab, not when the panel is being created).
    void select_pane(HWND host, panel_state& state, int index, bool focus)
    {
        if (index < 0 || index >= static_cast<int>(state.panes.size()) || index == state.current)
            return;

        HWND pane = state.panes[index];

        if (pane == nullptr)
        {
            // The panes put the keyboard focus in their search box or list while they
            // are created. That suits a window, but a panel must not take the focus
            // when the layout is built (Columns UI complains about it and moves the
            // focus away). So the panel is disabled while the pane is made, which
            // refuses the focus, and anything that still got through is undone.
            const HWND before = GetFocus();
            const bool wasEnabled = IsWindowEnabled(host) != FALSE;
            if (wasEnabled && !focus)
                EnableWindow(host, FALSE);

            pane = utag_search_pane_create(index, host);

            if (wasEnabled && !focus)
                EnableWindow(host, TRUE);

            if (!focus)
            {
                const HWND now = GetFocus();
                if (now != before && now != nullptr && (now == host || IsChild(host, now)))
                    SetFocus(before);
            }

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

        // Panes hidden while the panel was resized catch up when they are shown.
        layout_panel(host, state);
        place_pane(state, index);

        if (state.current >= 0 && state.panes[state.current] != nullptr)
            ShowWindow(state.panes[state.current], SW_HIDE);

        state.current = index;
        state.wanted = index;

        if (state.tab != nullptr)
            TabCtrl_SetCurSel(state.tab, index);

        ShowWindow(pane, SW_SHOW);

        if (focus)
        {
            const HWND first = GetNextDlgTabItem(pane, nullptr, FALSE);
            if (first != nullptr)
                SetFocus(first);
        }
    }

    // The colours or font of the user interface changed: the panes are made again so
    // their lists pick the new ones up.
    void rebuild_panes(HWND host, panel_state& state)
    {
        const bool hadFocus = GetFocus() != nullptr && IsChild(host, GetFocus());
        const int keep = state.current >= 0 ? state.current : state.wanted;

        for (size_t i = 0; i < state.panes.size(); ++i)
        {
            if (state.panes[i] != nullptr)
                DestroyWindow(state.panes[i]);

            state.panes[i] = nullptr;
            state.children[i].clear();
        }

        state.current = -1;
        apply_host_font(host, state);
        select_pane(host, state, keep, hadFocus);
        InvalidateRect(host, nullptr, TRUE);
    }

    INT_PTR CALLBACK panel_proc(HWND host, UINT msg, WPARAM wp, LPARAM lp)
    {
        auto* state = reinterpret_cast<panel_state*>(GetWindowLongPtrW(host, DWLP_USER));

        switch (msg)
        {
        case WM_INITDIALOG:
        {
            state = reinterpret_cast<panel_state*>(lp);
            SetWindowLongPtrW(host, DWLP_USER, lp);
            SetPropW(host, kUtagPanelHostProp, reinterpret_cast<HANDLE>(1));

            const size_t count = static_cast<size_t>(utag_search_pane_count());
            state->panes.assign(count, nullptr);
            state->original.assign(count, SIZE{});
            state->children.assign(count, std::vector<pane_child>());

            create_tabs(host, *state);

            // The hooks first, while only the tab strip exists: each pane adds the
            // hooks to its own controls.
            state->darkHooks.AddDialogWithControls(host);
            apply_host_font(host, *state);

            modeless_dialog_manager::g_add(host); // Tab / Enter / Esc keys

            const int wanted = (state->wanted >= 0 && state->wanted < static_cast<int>(count))
                ? state->wanted : 0;
            state->wanted = wanted;
            select_pane(host, *state, wanted, false);

            // See kMsgStartupCheck.
            PostMessageW(host, kMsgStartupCheck, 0, 0);
            return FALSE;
        }

        case WM_COMMAND:
        {
            if (state == nullptr)
                break;

            const int id = LOWORD(wp);

            // Enter and Esc arrive here (the dialog manager sends them to the panel); the
            // visible pane decides what they mean for it.
            if (id == IDOK || id == IDCANCEL)
            {
                const HWND pane = state->current >= 0 ? state->panes[state->current] : nullptr;
                if (pane != nullptr)
                    SendMessageW(pane, WM_COMMAND, MAKEWPARAM(id, 0), 0);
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
                select_pane(host, *state, TabCtrl_GetCurSel(state->tab), true);
                return TRUE;
            }
            break;
        }

        case WM_CONTEXTMENU:
            // A right-click that no control of a pane used travels up to the window that
            // holds the panel, and Columns UI answers it with its panel menu (Show caption,
            // Lock panel, Move up / down). Taking it here keeps that menu away; the panes'
            // own menus and the edit boxes' menus are not affected, as they never get this
            // far. Shift + right-click still reaches Columns UI.
            if (state != nullptr && state->blockContextMenu && GetKeyState(VK_SHIFT) >= 0)
                return TRUE;
            break;

        case WM_SIZE:
            if (state != nullptr && wp != SIZE_MINIMIZED)
                layout_panel(host, *state);
            return TRUE;

        case kMsgThemeChanged:
            // Several colour or font changes arrive together: wait for the last one.
            SetTimer(host, kTimerTheme, 200, nullptr);
            return TRUE;

        case kMsgStartupCheck:
            if (state != nullptr && state->startupChecksLeft > 0)
            {
                --state->startupChecksLeft;

                // Panes made with a different theme than the interface has now are
                // made again (nothing has been typed into them this early).
                if (!same_theme(utag_get_theme(), state->theme))
                    rebuild_panes(host, *state);

                if (state->startupChecksLeft > 0)
                    SetTimer(host, kTimerStartup, kStartupCheckDelayMs, nullptr);
            }
            return TRUE;

        case WM_TIMER:
            if (wp == kTimerTheme && state != nullptr)
            {
                KillTimer(host, kTimerTheme);
                rebuild_panes(host, *state);
                return TRUE;
            }
            if (wp == kTimerStartup && state != nullptr)
            {
                KillTimer(host, kTimerStartup);
                PostMessageW(host, kMsgStartupCheck, 0, 0);
                return TRUE;
            }
            break;

        case WM_DESTROY:
            KillTimer(host, kTimerTheme);
            KillTimer(host, kTimerStartup);
            break;

        case WM_NCDESTROY:
            modeless_dialog_manager::g_remove(host);
            RemovePropW(host, kUtagPanelHostProp);
            SetWindowLongPtrW(host, DWLP_USER, 0);
            delete state;
            break;

        default:
            break;
        }

        return FALSE;
    }

    // Makes the host window: a visible child of `parent`, sized later by the user
    // interface. `tab` is the tab to open.
    HWND create_panel_window(HWND parent, int tab, bool blockContextMenu)
    {
        constexpr WORD kButton = 0x0080;

        dialog_template t;
        t.begin(WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN | WS_CLIPSIBLINGS | DS_CONTROL,
            0, 0, kPanelDefaultWidth, kPanelDefaultHeight, L"", L"Segoe UI", 8);

        // Gives the dialog manager a default button, so Enter is reported to the panel
        // (and passed on to the visible pane). It has no size and is never shown.
        t.item(kButton, BS_DEFPUSHBUTTON, 0, 0, 0, 0, IDOK, L"");

        auto* state = new panel_state;
        state->wanted = tab;
        state->blockContextMenu = blockContextMenu;

        const HWND host = CreateDialogIndirectParamW(
            core_api::get_my_instance(), t.data(), parent,
            panel_proc, reinterpret_cast<LPARAM>(state));

        if (host == nullptr)
        {
            delete state;
            return nullptr;
        }

        return host;
    }

    int panel_current_tab(HWND host, int fallback)
    {
        if (host == nullptr || !IsWindow(host))
            return fallback;

        const auto* state = reinterpret_cast<const panel_state*>(GetWindowLongPtrW(host, DWLP_USER));
        return (state != nullptr && state->wanted >= 0) ? state->wanted : fallback;
    }

    void panel_select_tab(HWND host, int tab)
    {
        if (host == nullptr || !IsWindow(host))
            return;

        auto* state = reinterpret_cast<panel_state*>(GetWindowLongPtrW(host, DWLP_USER));
        if (state != nullptr)
            select_pane(host, *state, tab, false);
    }

    void panel_theme_changed(HWND host)
    {
        if (host != nullptr && IsWindow(host))
            PostMessageW(host, kMsgThemeChanged, 0, 0);
    }

    // The saved layout holds one little-endian 32-bit number: the selected tab.
    int tab_from_bytes(const void* data, size_t size)
    {
        if (data == nullptr || size < sizeof(int32_t))
            return 0;

        int32_t value = 0;
        memcpy(&value, data, sizeof(value));
        return (value >= 0 && value < utag_search_pane_count()) ? static_cast<int>(value) : 0;
    }
}

// =============================================================================
// Default UI element
// =============================================================================

namespace
{
    // {F9F18BA4-7320-4301-A51F-4421CA978B98}
    const GUID g_guid_search_dui =
    { 0xf9f18ba4, 0x7320, 0x4301, { 0xa5, 0x1f, 0x44, 0x21, 0xca, 0x97, 0x8b, 0x98 } };

    ui_element_config::ptr make_dui_config(int tab)
    {
        const int32_t value = tab;
        return ui_element_config::g_create(g_guid_search_dui, &value, sizeof(value));
    }

    class utag_search_dui : public ui_element_instance
    {
    public:
        utag_search_dui(ui_element_config::ptr cfg, ui_element_instance_callback_ptr callback)
            : m_callback(callback)
        {
            m_tab = tab_from_bytes(cfg->get_data(), cfg->get_data_size());
        }

        ~utag_search_dui()
        {
            if (m_hwnd != nullptr && IsWindow(m_hwnd))
                DestroyWindow(m_hwnd);
        }

        void initialize_window(HWND parent)
        {
            m_hwnd = create_panel_window(parent, m_tab, false);
        }

        HWND get_wnd() override
        {
            return m_hwnd;
        }

        void set_configuration(ui_element_config::ptr cfg) override
        {
            m_tab = tab_from_bytes(cfg->get_data(), cfg->get_data_size());
            panel_select_tab(m_hwnd, m_tab);
        }

        ui_element_config::ptr get_configuration() override
        {
            return make_dui_config(panel_current_tab(m_hwnd, m_tab));
        }

        // Newer SDKs ask the instance for its own identity (older ones never call these).
        GUID get_guid()
        {
            return g_get_guid();
        }

        GUID get_subclass()
        {
            return g_get_subclass();
        }

        void notify(const GUID& what, t_size param1, const void* param2, t_size param2size) override
        {
            if (what == ui_element_notify_colors_changed || what == ui_element_notify_font_changed)
                panel_theme_changed(m_hwnd);
        }

        static GUID g_get_guid()
        {
            return g_guid_search_dui;
        }

        static GUID g_get_subclass()
        {
            return ui_element_subclass_utility;
        }

        static void g_get_name(pfc::string_base& out)
        {
            out = "Utag Search Directories";
        }

        static const char* g_get_description()
        {
            return "Search Radio Browser, TuneIn, Icecast and RCAST and import stations as utag files.";
        }

        static ui_element_config::ptr g_get_default_configuration()
        {
            return make_dui_config(0);
        }

    private:
        ui_element_instance_callback_ptr m_callback;
        HWND m_hwnd = nullptr;
        int m_tab = 0;
    };

    // The ui_element service, written out instead of with the SDK's ui_element_impl
    // helper (its form differs between SDK versions).
    class utag_search_dui_service : public ui_element
    {
    public:
        GUID get_guid() override
        {
            return utag_search_dui::g_get_guid();
        }

        GUID get_subclass() override
        {
            return utag_search_dui::g_get_subclass();
        }

        void get_name(pfc::string_base& out) override
        {
            utag_search_dui::g_get_name(out);
        }

        ui_element_instance_ptr instantiate(HWND parent, ui_element_config::ptr cfg,
            ui_element_instance_callback_ptr callback) override
        {
            service_nnptr_t<utag_search_dui> item =
                new service_impl_t<utag_search_dui>(cfg, callback);
            item->initialize_window(parent);
            return item;
        }

        ui_element_config::ptr get_default_configuration() override
        {
            return utag_search_dui::g_get_default_configuration();
        }

        ui_element_children_enumerator_ptr enumerate_children(ui_element_config::ptr) override
        {
            return nullptr;
        }

        bool get_description(pfc::string_base& out) override
        {
            out = utag_search_dui::g_get_description();
            return true;
        }
    };

    service_factory_single_t<utag_search_dui_service> g_utag_search_dui_factory;
}

// =============================================================================
// Columns UI panel
// =============================================================================

#ifdef UTAG_HAVE_CUI_PANEL

namespace
{
    // {598B6FC5-C5F8-4A03-81D3-4ECCC0A76354}
    const GUID g_guid_search_cui =
    { 0x598b6fc5, 0xc5f8, 0x4a03, { 0x81, 0xd3, 0x4e, 0xcc, 0xc0, 0xa7, 0x63, 0x54 } };

    // Columns UI tells every panel when its colours or fonts change.
    class cui_theme_watch :
        public cui::colours::common_callback,
        public cui::fonts::common_callback
    {
    public:
        void attach(HWND host)
        {
            m_host = host;

            static_api_ptr_t<cui::colours::manager> colours;
            colours->register_common_callback(this);

            static_api_ptr_t<cui::fonts::manager> fonts;
            fonts->register_common_callback(this);
        }

        void detach()
        {
            if (m_host == nullptr)
                return;

            m_host = nullptr;

            static_api_ptr_t<cui::colours::manager> colours;
            colours->deregister_common_callback(this);

            static_api_ptr_t<cui::fonts::manager> fonts;
            fonts->deregister_common_callback(this);
        }

        void on_colour_changed(uint32_t) const override { changed(); }
        void on_bool_changed(uint32_t) const override { changed(); }
        void on_font_changed(uint32_t) const override { changed(); }

    private:
        void changed() const
        {
            panel_theme_changed(m_host);
        }

        HWND m_host = nullptr;
    };

    class utag_search_cui : public uie::window
    {
    public:
        const GUID& get_extension_guid() const override
        {
            return g_guid_search_cui;
        }

        void get_name(pfc::string_base& out) const override
        {
            out = "Utag Search Directories";
        }

        void get_category(pfc::string_base& out) const override
        {
            out = "Panels";
        }

        bool get_description(pfc::string_base& out) const override
        {
            out = "Search Radio Browser, TuneIn, Icecast and RCAST and import stations as utag files.";
            return true;
        }

        unsigned get_type() const override
        {
            return uie::type_panel;
        }

        bool is_available(const uie::window_host_ptr&) const override
        {
            return true;
        }

        // (not a virtual of uie::window in every SDK version, so no override)
        const uie::window_host_ptr& get_host() const
        {
            return m_host;
        }

        HWND get_wnd() const override
        {
            return m_hwnd;
        }

        HWND create_or_transfer_window(HWND parent, const uie::window_host_ptr& host,
            const ui_helpers::window_position_t& position) override
        {
            if (m_hwnd != nullptr)
            {
                // Moved to another place in the layout: the window and its panes stay.
                ShowWindow(m_hwnd, SW_HIDE);
                SetParent(m_hwnd, parent);
                m_host->relinquish_ownership(m_hwnd);
                m_host = host;
            }
            else
            {
                m_host = host;
                m_hwnd = create_panel_window(parent, m_tab, true);
                if (m_hwnd != nullptr)
                    m_watch.attach(m_hwnd);
            }

            if (m_hwnd != nullptr)
                SetWindowPos(m_hwnd, nullptr, position.x, position.y,
                    static_cast<int>(position.cx), static_cast<int>(position.cy),
                    SWP_NOZORDER);

            return m_hwnd;
        }

        void destroy_window() override
        {
            m_tab = panel_current_tab(m_hwnd, m_tab);
            m_watch.detach();

            if (m_hwnd != nullptr)
                DestroyWindow(m_hwnd);

            m_hwnd = nullptr;
            m_host.release();
        }

        void set_config(stream_reader* reader, t_size size, abort_callback& abort) override
        {
            if (size >= sizeof(int32_t))
            {
                int32_t value = 0;
                reader->read_lendian_t(value, abort);
                m_tab = (value >= 0 && value < utag_search_pane_count()) ? static_cast<int>(value) : 0;
                panel_select_tab(m_hwnd, m_tab);
            }
        }

        void get_config(stream_writer* writer, abort_callback& abort) const override
        {
            const int32_t value = panel_current_tab(m_hwnd, m_tab);
            writer->write_lendian_t(value, abort);
        }

    private:
        uie::window_host_ptr m_host;
        HWND m_hwnd = nullptr;
        int m_tab = 0;
        cui_theme_watch m_watch;
    };

    uie::window_factory<utag_search_cui> g_utag_search_cui_factory;
}

#endif // UTAG_HAVE_CUI_PANEL

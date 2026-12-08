#include "utag_ui.h"
#include "utag_theme.h"

#include <commctrl.h>

// -----------------------------------------------------------------------------
// File > Utag Input > Import...
//
// One window for importing stations without picking them by hand. It has a tab
// for each import method:
//
//   Radio Browser  filters (name, tag, country, codec, bitrate) and a maximum
//   TuneIn         search by station name, artist or song, and a maximum
//   Icecast        search terms and a maximum
//
// Like the Search Directories window, each tab is a child dialog (a "pane", made
// by a factory in the file that implements it) created the first time its tab is
// opened. The window only owns the tab strip, the Close button and the keyboard:
// Enter and Esc are handed to the visible pane. A pane closes the window with
// utag_import_window_close() once its import has started.
// -----------------------------------------------------------------------------

namespace
{
    constexpr int kIdImportTabs = 1801;
    constexpr int kIdImportClose = 1802;

    // Layout, in dialog units: 8 margin, 14 tab strip, then the pane, then Close.
    constexpr int kMargin = 8;
    constexpr int kTabTop = 6;
    constexpr int kTabHeight = 14;
    constexpr int kPaneTop = 22;
    constexpr int kCloseTop = kPaneTop + kUtagImportPaneHeight + 6;
    constexpr int kCloseWidth = 50;
    constexpr int kCloseHeight = 14;
    constexpr int kWindowWidth = kMargin + kUtagImportPaneWidth + kMargin;
    constexpr int kWindowHeight = kCloseTop + kCloseHeight + 8;

    enum pane_index
    {
        pane_radio_browser = 0,
        pane_tunein,
        pane_icecast,
        pane_count
    };

    struct pane_def
    {
        const wchar_t* title;
        HWND(*create)(HWND parent);
    };

    const pane_def kPanes[pane_count] =
    {
        { L"Radio Browser", utag_create_radio_import_pane },
        { L"TuneIn", utag_create_tunein_import_pane },
        { L"Icecast", utag_create_icecast_import_pane },
    };

    // The window is modeless: state lives on the heap, freed in WM_NCDESTROY.
    struct import_state
    {
        fb2k::CCoreDarkModeHooks darkHooks;
        HWND tab = nullptr;
        HWND panes[pane_count] = {};
        int current = -1;
        RECT paneArea = {}; // client pixels
    };

    HWND g_importWnd = nullptr; // the one open window, if any
    int g_lastPane = pane_radio_browser; // the tab that was showing, for the next time

    // The tab strip is made at run time: an in-memory dialog template only takes
    // control classes by atom, and the tab control has none.
    void create_tabs(HWND dlg, import_state& state)
    {
        INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_TAB_CLASSES };
        InitCommonControlsEx(&icc);

        RECT tabRect = { kMargin, kTabTop, kMargin + kUtagImportPaneWidth, kTabTop + kTabHeight };
        MapDialogRect(dlg, &tabRect);

        state.paneArea = { kMargin, kPaneTop, kMargin + kUtagImportPaneWidth,
            kPaneTop + kUtagImportPaneHeight };
        MapDialogRect(dlg, &state.paneArea);

        state.tab = CreateWindowExW(
            0, WC_TABCONTROLW, L"",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | TCS_TABS,
            tabRect.left, tabRect.top,
            tabRect.right - tabRect.left, tabRect.bottom - tabRect.top,
            dlg,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdImportTabs)),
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

        // First in tab order.
        SetWindowPos(state.tab, HWND_TOP, 0, 0, 0, 0,
            SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }

    // Shows a pane, creating it the first time.
    void select_pane(HWND dlg, import_state& state, int index)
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
        }

        SetWindowPos(pane, HWND_TOP, state.paneArea.left, state.paneArea.top,
            state.paneArea.right - state.paneArea.left,
            state.paneArea.bottom - state.paneArea.top, SWP_NOACTIVATE);

        if (state.current >= 0 && state.panes[state.current] != nullptr)
            ShowWindow(state.panes[state.current], SW_HIDE);

        state.current = index;
        g_lastPane = index;

        if (state.tab != nullptr)
            TabCtrl_SetCurSel(state.tab, index);

        ShowWindow(pane, SW_SHOW);

        // Keyboard focus to the pane's first control.
        const HWND first = GetNextDlgTabItem(pane, nullptr, FALSE);
        if (first != nullptr)
            SetFocus(first);
    }

    INT_PTR CALLBACK import_window_proc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
    {
        auto* state = reinterpret_cast<import_state*>(GetWindowLongPtrW(dlg, DWLP_USER));

        switch (msg)
        {
        case WM_INITDIALOG:
        {
            state = reinterpret_cast<import_state*>(lp);
            SetWindowLongPtrW(dlg, DWLP_USER, lp);
            utag_center_dialog(dlg);

            create_tabs(dlg, *state);

            // The hooks first, while only the tab strip and Close exist: each pane
            // adds the hooks to its own controls.
            state->darkHooks.AddDialogWithControls(dlg);
            utag_theme_apply_font_to_dialog(dlg, utag_get_theme()); // the UI's font

            modeless_dialog_manager::g_add(dlg); // Tab / Enter / Esc keys

            select_pane(dlg, *state, g_lastPane);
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

            if (id == kIdImportClose)
            {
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

        case WM_CLOSE:
            DestroyWindow(dlg);
            return TRUE;

        case WM_NCDESTROY:
            modeless_dialog_manager::g_remove(dlg);
            SetWindowLongPtrW(dlg, DWLP_USER, 0);

            if (g_importWnd == dlg)
                g_importWnd = nullptr;

            delete state;
            break;

        default:
            break;
        }

        return FALSE;
    }
}

void utag_import_window_close(HWND pane)
{
    const HWND root = GetAncestor(pane, GA_ROOT);
    if (root == nullptr)
        return;

    // Hidden at once: the caller may go on to show a progress window, and this one
    // should not stay on screen behind it until the close message is handled.
    ShowWindow(root, SW_HIDE);
    PostMessageW(root, WM_CLOSE, 0, 0);
}

// Opens the (modeless) window, or brings the open one to the front.
void utag_open_import(HWND owner)
{
    if (g_importWnd != nullptr && IsWindow(g_importWnd))
    {
        ShowWindow(g_importWnd, SW_RESTORE);
        SetForegroundWindow(g_importWnd);
        return;
    }

    constexpr WORD kButton = 0x0080;

    dialog_template t;
    // DS_MODALFRAME (WS_EX_DLGMODALFRAME) leaves the application icon out of the title bar.
    t.begin(WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER,
        0, 0, kWindowWidth, kWindowHeight, L"Import", L"Segoe UI", 8);

    // Gives the dialog manager a default button, so Enter is reported to this window
    // (and passed on to the visible pane). It has no size and is never shown.
    t.item(kButton, BS_DEFPUSHBUTTON, 0, 0, 0, 0, IDOK, L"");

    t.item(kButton, BS_PUSHBUTTON | WS_TABSTOP,
        kWindowWidth - kMargin - kCloseWidth, kCloseTop, kCloseWidth, kCloseHeight,
        kIdImportClose, L"Close");

    auto* state = new import_state;
    const HWND dlg = CreateDialogIndirectParamW(
        core_api::get_my_instance(), t.data(), owner,
        import_window_proc, reinterpret_cast<LPARAM>(state));

    if (dlg == nullptr)
    {
        delete state;
        return;
    }

    g_importWnd = dlg;
    ShowWindow(dlg, SW_SHOW);
    SetForegroundWindow(dlg);
}

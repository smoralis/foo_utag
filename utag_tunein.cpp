#include "utag_tunein.h"
#include "utag_theme.h"

// -----------------------------------------------------------------------------
// The TuneIn tab of File > Utag Input > Import... (the window is in
// utag_import_window.cpp).
//
// Searches TuneIn by station name, artist or song and imports the first N
// stations found as .utag files (see utag_tunein_api.cpp). To pick stations
// by hand, use the TuneIn browser (utag_tunein_browser.cpp).
// -----------------------------------------------------------------------------

namespace
{
    constexpr int kIdTiQuery = 1201;
    constexpr int kIdTiStation = 1202; // station / artist / song must stay contiguous
    constexpr int kIdTiArtist = 1203;
    constexpr int kIdTiSong = 1204;
    constexpr int kIdTiLimit = 1205;
    constexpr int kIdTiStatus = 1206;

    // The pane lives in the modeless Import window, so its state lives on the heap
    // and is freed in WM_NCDESTROY.
    struct tunein_prompt_state
    {
        fb2k::CCoreDarkModeHooks darkHooks;
    };

    INT_PTR CALLBACK tunein_prompt_proc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
    {
        auto* state = reinterpret_cast<tunein_prompt_state*>(
            GetWindowLongPtrW(dlg, DWLP_USER));

        switch (msg)
        {
        case WM_INITDIALOG:
        {
            state = reinterpret_cast<tunein_prompt_state*>(lp);
            SetWindowLongPtrW(dlg, DWLP_USER, lp);

            state->darkHooks.AddDialogWithControls(dlg);
            utag_theme_apply_font_to_dialog(dlg, utag_get_theme()); // the UI's font

            CheckRadioButton(dlg, kIdTiStation, kIdTiSong, kIdTiStation);

            // Focus is set by the Import window when the tab is shown.
            return FALSE;
        }

        case WM_COMMAND:
        {
            const int id = LOWORD(wp);

            if (id == IDCANCEL)
            {
                utag_import_window_close(dlg);
                return TRUE;
            }

            if (id == IDOK && state != nullptr)
            {
                const std::string text =
                    wide_to_utf8(trim_wide(read_dialog_text(dlg, kIdTiQuery)));

                if (text.empty())
                {
                    SetDlgItemTextW(dlg, kIdTiStatus, L"Enter something to search for.");
                    SetFocus(GetDlgItem(dlg, kIdTiQuery));
                    return TRUE;
                }

                long limit = 25;
                const std::wstring limitText = trim_wide(read_dialog_text(dlg, kIdTiLimit));
                if (!limitText.empty())
                {
                    wchar_t* end = nullptr;
                    limit = std::wcstol(limitText.c_str(), &end, 10);
                    if (end == nullptr || *end != L'\0' || limit < 1 || limit > 5000)
                    {
                        SetDlgItemTextW(dlg, kIdTiStatus,
                            L"Maximum stations must be between 1 and 5000.");
                        SetFocus(GetDlgItem(dlg, kIdTiLimit));
                        return TRUE;
                    }
                }

                tunein_search_request request;
                request.text = text;
                request.limit = limit;
                if (IsDlgButtonChecked(dlg, kIdTiArtist) == BST_CHECKED)
                    request.kind = tunein_kind::artist;
                else if (IsDlgButtonChecked(dlg, kIdTiSong) == BST_CHECKED)
                    request.kind = tunein_kind::song;

                // May ask for the default folder the first time; keep this
                // window open if that is cancelled.
                std::wstring parentFolder;
                const HWND root = GetAncestor(dlg, GA_ROOT);
                EnableWindow(root, FALSE);
                const bool haveFolder = get_default_folder(parentFolder, false);
                EnableWindow(root, TRUE);

                if (!haveFolder)
                    return TRUE;

                utag_import_window_close(dlg);
                tunein_start_search_import(request, parentFolder);
                return TRUE;
            }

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

    // Creates the TuneIn pane of the Import window: a child dialog.
    HWND create_tunein_import_pane(HWND parent)
    {
        constexpr WORD kButton = 0x0080, kEdit = 0x0081, kStatic = 0x0082;
        constexpr DWORD kEditStyle = ES_AUTOHSCROLL | WS_BORDER | WS_TABSTOP;

        dialog_template t;
        t.begin(WS_CHILD | DS_CONTROL,
            0, 0, kUtagImportPaneWidth, kUtagImportPaneHeight, L"", L"Segoe UI", 8);

        t.item(kStatic, SS_LEFT, 8, 12, 60, 10, 0xFFFF, L"Search for:");
        t.item(kEdit, kEditStyle, 72, 10, 220, 13, kIdTiQuery, L"");

        t.item(kStatic, SS_LEFT, 8, 30, 60, 10, 0xFFFF, L"Search by:");
        t.item(kButton, BS_AUTORADIOBUTTON | WS_GROUP | WS_TABSTOP, 72, 29, 58, 10,
            kIdTiStation, L"Station name");
        t.item(kButton, BS_AUTORADIOBUTTON, 134, 29, 52, 10, kIdTiArtist, L"Artist");
        t.item(kButton, BS_AUTORADIOBUTTON, 190, 29, 62, 10, kIdTiSong, L"Song title");

        t.item(kStatic, SS_LEFT, 8, 48, 60, 10, 0xFFFF, L"Max stations:");
        t.item(kEdit, kEditStyle | ES_NUMBER, 72, 46, 60, 13, kIdTiLimit, L"25");

        t.item(kStatic, SS_LEFT, 8, 68, 284, 30, 0xFFFF,
            L"Each station needs a further request to find its stream, so a large "
            L"number takes a while. To choose stations by hand, use the TuneIn tab of "
            L"File > Utag Input > Search Directories.");

        t.item(kStatic, SS_LEFT, 8, 134, 226, 10, kIdTiStatus, L"");

        // Enter is handled by the Import window (its hidden default button), which
        // passes it on to this pane as IDOK.
        t.item(kButton, BS_PUSHBUTTON | WS_TABSTOP, 240, 132, 52, 14, IDOK, L"Import");

        auto* state = new tunein_prompt_state;
        const HWND dlg = CreateDialogIndirectParamW(
            core_api::get_my_instance(), t.data(), parent,
            tunein_prompt_proc, reinterpret_cast<LPARAM>(state));

        if (dlg == nullptr)
        {
            delete state;
            return nullptr;
        }

        return dlg;
    }
}

HWND utag_create_tunein_import_pane(HWND parent)
{
    return create_tunein_import_pane(parent);
}

#pragma once

// -----------------------------------------------------------------------------
// Colors and fonts of the user interface that hosts foobar2000.
//
// The windows of this component (the Search window, Station logo) show
// lists that are drawn with explicit colors. This header finds the colors and the
// list font the active user interface defines, so those lists match the rest of
// the player:
//
//  * Default UI (DUI): foobar2000's ui_config_manager (ui_color_text,
//    ui_color_background, ui_color_selection, ui_font_lists).
//  * Columns UI (CUI): the Columns UI SDK's colour and font helpers (global
//    colours, "Items" font). Compiled in only when the Columns UI SDK headers
//    can be found as "columns_ui-sdk/colours.h" and "columns_ui-sdk/fonts.h";
//    add the folder that contains "columns_ui-sdk" to the include path. The SDK's
//    own source files must be built into the component too (reference the
//    columns_ui-sdk project, or add its .cpp files), otherwise the link fails with
//    unresolved cui::colours::manager::class_guid. Define UTAG_NO_CUI_SDK in the
//    project's preprocessor definitions to build without Columns UI support.
//
// Which one is used follows the main window's class ("Automatic") or the choice
// in Preferences > Tools > Utag Input > Colours and fonts.
// -----------------------------------------------------------------------------

#include "utag_ui.h"

#include <commctrl.h>
#include <uxtheme.h>
#include <algorithm>
#include <cwchar>
#include <memory>
#include <vector>
#include <string>

#if defined(__has_include) && !defined(UTAG_NO_CUI_SDK)
#if __has_include("columns_ui-sdk/colours.h") && __has_include("columns_ui-sdk/fonts.h")
#include "columns_ui-sdk/colours.h"
#include "columns_ui-sdk/fonts.h"
#define UTAG_HAVE_CUI_SDK 1
#endif
#endif

enum utag_theme_source
{
    utag_theme_automatic = 0,
    utag_theme_dui = 1,
    utag_theme_cui = 2,
    utag_theme_system = 3
};

// A font that is either owned by the UI (not deleted here) or created here.
struct utag_theme_font
{
    HFONT handle = nullptr;
    bool owned = false;

    utag_theme_font() = default;
    utag_theme_font(const utag_theme_font&) = delete;
    utag_theme_font& operator=(const utag_theme_font&) = delete;

    ~utag_theme_font()
    {
        if (owned && handle != nullptr)
            DeleteObject(handle);
    }
};

struct utag_theme
{
    bool valid = false; // false: the caller keeps its system / dark mode defaults
    COLORREF text = 0;
    COLORREF background = 0;
    bool hasSelection = false;       // selection colors below were given by the UI
    COLORREF selectionText = 0;
    COLORREF selectionBackground = 0;
    std::shared_ptr<utag_theme_font> font; // list font; may be null even when valid
};

inline bool utag_theme_is_dark(const utag_theme& theme)
{
    const int luminance =
        (GetRValue(theme.background) * 299 +
            GetGValue(theme.background) * 587 +
            GetBValue(theme.background) * 114) / 1000;
    return luminance < 128;
}

namespace utag_theme_detail
{
    inline int luminance(COLORREF c)
    {
        return (GetRValue(c) * 299 + GetGValue(c) * 587 + GetBValue(c) * 114) / 1000;
    }

    // `percent` of b mixed into a.
    inline COLORREF blend(COLORREF a, COLORREF b, int percent)
    {
        const auto mix = [&](int x, int y) { return (x * (100 - percent) + y * percent) / 100; };
        return RGB(mix(GetRValue(a), GetRValue(b)),
            mix(GetGValue(a), GetGValue(b)),
            mix(GetBValue(a), GetBValue(b)));
    }

    // Main window class of each user interface module.
    constexpr const wchar_t* kDuiClass = L"{97E27FAA-C0B3-4b8e-A693-ED7881E99FC1}";
    constexpr const wchar_t* kCuiClass = L"{E7076D1C-A7BF-4f39-B771-BCBE88F2A2A8}";

    inline int detect_host()
    {
        try
        {
            const HWND main = core_api::get_main_window();
            if (main == nullptr)
                return utag_theme_system;

            wchar_t cls[96] = {};
            GetClassNameW(main, cls, _countof(cls));

            if (_wcsicmp(cls, kCuiClass) == 0)
                return utag_theme_cui;
            if (_wcsicmp(cls, kDuiClass) == 0)
                return utag_theme_dui;
        }
        catch (...)
        {
        }

        return utag_theme_system;
    }

    // A Default UI color: the user's override when there is one, otherwise the
    // matching system color (dark mode aware, through ui_config_manager).
    inline COLORREF dui_color(const ui_config_manager::ptr& config, const GUID& what, int fallbackSysColor)
    {
        t_ui_color color = 0;
        if (config->query_color(what, color))
            return color;

        const int index = ui_color_to_sys_color_index(what);
        return config->getSysColor(index >= 0 ? index : fallbackSysColor);
    }

    inline bool query_dui(utag_theme& out)
    {
        try
        {
            const ui_config_manager::ptr config = ui_config_manager::get();

            out.text = dui_color(config, ui_color_text, COLOR_WINDOWTEXT);
            out.background = dui_color(config, ui_color_background, COLOR_WINDOW);

            // The selection background; the text on it is picked for contrast.
            out.selectionBackground = dui_color(config, ui_color_selection, COLOR_HIGHLIGHT);
            out.selectionText = luminance(out.selectionBackground) < 140
                ? RGB(255, 255, 255) : RGB(0, 0, 0);
            out.hasSelection = true;

            // The UI's font handle is only valid until the next font change, so a
            // copy is made: it can then safely outlive such a change while a window
            // using it is open.
            const HFONT uiFont = (HFONT)config->query_font(ui_font_lists);
            LOGFONT lf = {};
            if (uiFont != nullptr && GetObject(uiFont, sizeof(lf), &lf) != 0)
            {
                const HFONT copy = CreateFontIndirect(&lf);
                if (copy != nullptr)
                {
                    out.font = std::make_shared<utag_theme_font>();
                    out.font->handle = copy;
                    out.font->owned = true;
                }
            }

            out.valid = true;
            return true;
        }
        catch (...)
        {
            return false;
        }
    }

    inline bool query_cui(utag_theme& out)
    {
#ifdef UTAG_HAVE_CUI_SDK
        try
        {
            const cui::colours::helper colours; // the global Columns UI colours
            out.text = colours.get_colour(cui::colours::colour_text);
            out.background = colours.get_colour(cui::colours::colour_background);
            out.selectionText = colours.get_colour(cui::colours::colour_selection_text);
            out.selectionBackground =
                colours.get_colour(cui::colours::colour_selection_background);
            out.hasSelection = true;

            LOGFONT lf = {};
            static_api_ptr_t<cui::fonts::manager> fonts;
            fonts->get_font(cui::fonts::font_type_items, lf);

            const HFONT font = CreateFontIndirect(&lf);
            if (font != nullptr)
            {
                out.font = std::make_shared<utag_theme_font>();
                out.font->handle = font;
                out.font->owned = true;
            }

            out.valid = true;
            return true;
        }
        catch (...)
        {
            return false;
        }
#else
        (void)out;
        return false;
#endif
    }

    inline LRESULT CALLBACK font_keeper_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,
        UINT_PTR id, DWORD_PTR data)
    {
        if (msg == WM_NCDESTROY)
        {
            RemoveWindowSubclass(hwnd, font_keeper_proc, id);
            delete reinterpret_cast<std::shared_ptr<utag_theme_font>*>(data);
        }

        return DefSubclassProc(hwnd, msg, wp, lp);
    }
}

// The colors and font of the user interface the preferences ask for.
inline utag_theme utag_get_theme()
{
    utag_theme theme;

    int source = g_cfg_theme_source;
    if (source < utag_theme_automatic || source > utag_theme_system)
        source = utag_theme_automatic;

    if (source == utag_theme_system)
        return theme;

    if (source == utag_theme_automatic)
        source = utag_theme_detail::detect_host();

    if (source == utag_theme_cui)
        utag_theme_detail::query_cui(theme);
    else if (source == utag_theme_dui)
        utag_theme_detail::query_dui(theme);

    return theme;
}

// Gives a control the theme's font. A font created here is kept alive until the
// control is destroyed.
inline void utag_theme_apply_font(HWND control, const utag_theme& theme)
{
    if (control == nullptr || !theme.valid || !theme.font || theme.font->handle == nullptr)
        return;

    SendMessageW(control, WM_SETFONT,
        reinterpret_cast<WPARAM>(theme.font->handle), TRUE);

    auto* keeper = new std::shared_ptr<utag_theme_font>(theme.font);
    if (!SetWindowSubclass(control, utag_theme_detail::font_keeper_proc, 0x5554,
        reinterpret_cast<DWORD_PTR>(keeper)))
        delete keeper;
}

// Gives a whole window - the dialog itself and every control in it: labels, edit
// boxes, buttons, check boxes, lists - the theme's font, so all of its text is in
// the one font the user interface defines. The font is kept alive until the
// dialog is destroyed (which is after all of its controls are).
inline void utag_theme_apply_font_to_dialog(HWND dlg, const utag_theme& theme)
{
    if (dlg == nullptr || !theme.valid || !theme.font || theme.font->handle == nullptr)
        return;

    const WPARAM font = reinterpret_cast<WPARAM>(theme.font->handle);

    SendMessageW(dlg, WM_SETFONT, font, FALSE);

    EnumChildWindows(dlg,
        [](HWND child, LPARAM param) -> BOOL
        {
            SendMessageW(child, WM_SETFONT, static_cast<WPARAM>(param), TRUE);
            return TRUE;
        },
        static_cast<LPARAM>(font));

    auto* keeper = new std::shared_ptr<utag_theme_font>(theme.font);
    if (!SetWindowSubclass(dlg, utag_theme_detail::font_keeper_proc, 0x5557,
        reinterpret_cast<DWORD_PTR>(keeper)))
        delete keeper;

    InvalidateRect(dlg, nullptr, TRUE);
}

// -----------------------------------------------------------------------------
// Themed list box (the browse windows)
//
// The browse windows' result lists are plain list boxes that foobar2000's dark
// mode hooks color. utag_theme_listbox_attach turns one into an owner-drawn list
// (the list must have LBS_OWNERDRAWFIXED | LBS_HASSTRINGS in its style) that is
// drawn in the user interface's colors and font. It works through a subclass of
// the dialog, installed after the hooks so it sees the messages first:
// WM_CTLCOLORLISTBOX (the background), WM_MEASUREITEM and WM_DRAWITEM (the rows).
// Nothing else in the dialog proc needs to change.
// -----------------------------------------------------------------------------

namespace utag_theme_detail
{
    struct listbox_theme
    {
        HWND list = nullptr;
        COLORREF text = 0;
        COLORREF background = 0;
        COLORREF selectionText = 0;
        COLORREF selectionBackground = 0;
        HBRUSH brush = nullptr;

        listbox_theme() = default;
        listbox_theme(const listbox_theme&) = delete;
        listbox_theme& operator=(const listbox_theme&) = delete;

        ~listbox_theme()
        {
            if (brush != nullptr)
                DeleteObject(brush);
        }
    };

    inline int listbox_item_height(HWND list)
    {
        int height = 16;

        const HDC dc = GetDC(list);
        if (dc != nullptr)
        {
            const HFONT font = reinterpret_cast<HFONT>(SendMessageW(list, WM_GETFONT, 0, 0));
            const HGDIOBJ old = font != nullptr ? SelectObject(dc, font) : nullptr;

            TEXTMETRICW tm = {};
            if (GetTextMetricsW(dc, &tm))
                height = tm.tmHeight + tm.tmExternalLeading + 4;

            if (old != nullptr)
                SelectObject(dc, old);
            ReleaseDC(list, dc);
        }

        return height;
    }

    inline void draw_listbox_item(const DRAWITEMSTRUCT& dis, const listbox_theme& theme)
    {
        const bool selected = (dis.itemState & ODS_SELECTED) != 0;

        const HBRUSH fill = CreateSolidBrush(selected ? theme.selectionBackground : theme.background);
        FillRect(dis.hDC, &dis.rcItem, fill);
        DeleteObject(fill);

        if (dis.itemID == static_cast<UINT>(-1))
            return; // an empty list asking for its focus rectangle

        std::wstring text;
        const LRESULT length = SendMessageW(dis.hwndItem, LB_GETTEXTLEN, dis.itemID, 0);
        if (length > 0 && length != LB_ERR)
        {
            text.resize(static_cast<size_t>(length));
            const LRESULT copied = SendMessageW(dis.hwndItem, LB_GETTEXT, dis.itemID,
                reinterpret_cast<LPARAM>(text.data()));
            if (copied == LB_ERR)
                text.clear();
            else
                text.resize(static_cast<size_t>(copied));
        }

        const HFONT font = reinterpret_cast<HFONT>(SendMessageW(dis.hwndItem, WM_GETFONT, 0, 0));
        const HGDIOBJ old = font != nullptr ? SelectObject(dis.hDC, font) : nullptr;

        SetBkMode(dis.hDC, TRANSPARENT);
        SetTextColor(dis.hDC, selected ? theme.selectionText : theme.text);

        RECT rc = dis.rcItem;
        rc.left += 3;
        rc.right -= 2;
        DrawTextW(dis.hDC, text.c_str(), static_cast<int>(text.size()), &rc,
            DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

        if (old != nullptr)
            SelectObject(dis.hDC, old);

        if ((dis.itemState & ODS_FOCUS) != 0 && (dis.itemState & ODS_NOFOCUSRECT) == 0)
            DrawFocusRect(dis.hDC, &dis.rcItem);
    }

    inline LRESULT CALLBACK listbox_dialog_proc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp,
        UINT_PTR id, DWORD_PTR data)
    {
        auto* theme = reinterpret_cast<listbox_theme*>(data);

        switch (msg)
        {
        case WM_CTLCOLORLISTBOX:
            if (reinterpret_cast<HWND>(lp) == theme->list)
            {
                const HDC dc = reinterpret_cast<HDC>(wp);
                SetTextColor(dc, theme->text);
                SetBkColor(dc, theme->background);
                return reinterpret_cast<LRESULT>(theme->brush);
            }
            break;

        case WM_MEASUREITEM:
        {
            auto* measure = reinterpret_cast<MEASUREITEMSTRUCT*>(lp);
            if (measure != nullptr && measure->CtlType == ODT_LISTBOX &&
                measure->CtlID == static_cast<UINT>(GetDlgCtrlID(theme->list)))
            {
                measure->itemHeight = static_cast<UINT>(listbox_item_height(theme->list));
                return TRUE;
            }
            break;
        }

        case WM_DRAWITEM:
        {
            const auto* draw = reinterpret_cast<const DRAWITEMSTRUCT*>(lp);
            if (draw != nullptr && draw->CtlType == ODT_LISTBOX && draw->hwndItem == theme->list)
            {
                draw_listbox_item(*draw, *theme);
                return TRUE;
            }
            break;
        }

        case WM_NCDESTROY:
            RemoveWindowSubclass(dlg, listbox_dialog_proc, id);
            delete theme;
            break;
        }

        return DefSubclassProc(dlg, msg, wp, lp);
    }
}

// Call from WM_INITDIALOG after the dark mode hooks were added to the dialog.
inline void utag_theme_listbox_attach(HWND dlg, HWND list)
{
    using namespace utag_theme_detail;

    if (dlg == nullptr || list == nullptr)
        return;

    const utag_theme theme = utag_get_theme();
    auto* colors = new listbox_theme;
    colors->list = list;

    if (theme.valid)
    {
        colors->text = theme.text;
        colors->background = theme.background;
    }
    else
    {
        // No UI colors: keep what the dialog hands out today (foobar2000's dark mode
        // hooks, or the system colors).
        colors->text = GetSysColor(COLOR_WINDOWTEXT);
        colors->background = GetSysColor(COLOR_WINDOW);

        const HDC dc = GetDC(dlg);
        if (dc != nullptr)
        {
            SendMessageW(dlg, WM_CTLCOLORLISTBOX, reinterpret_cast<WPARAM>(dc),
                reinterpret_cast<LPARAM>(list));
            colors->text = GetTextColor(dc);
            colors->background = GetBkColor(dc);
            ReleaseDC(dlg, dc);
        }
    }

    if (theme.valid && theme.hasSelection)
    {
        colors->selectionText = theme.selectionText;
        colors->selectionBackground = theme.selectionBackground;
    }
    else if (luminance(colors->background) < 128)
    {
        colors->selectionText = colors->text;
        colors->selectionBackground = blend(colors->background, colors->text, 28);
    }
    else
    {
        colors->selectionText = GetSysColor(COLOR_HIGHLIGHTTEXT);
        colors->selectionBackground = GetSysColor(COLOR_HIGHLIGHT);
    }

    colors->brush = CreateSolidBrush(colors->background);

    utag_theme_apply_font_to_dialog(dlg, theme); // every control, list included

    if (luminance(colors->background) < 128)
        SetWindowTheme(list, L"DarkMode_Explorer", nullptr); // dark scroll bars

    SendMessageW(list, LB_SETITEMHEIGHT, 0, listbox_item_height(list));

    if (!SetWindowSubclass(dlg, listbox_dialog_proc,
        reinterpret_cast<UINT_PTR>(list), reinterpret_cast<DWORD_PTR>(colors)))
    {
        delete colors;
        return;
    }

    InvalidateRect(list, nullptr, TRUE);
}

// -----------------------------------------------------------------------------
// Themed list view (Search all, Station logo)
//
// A SysListView32 draws its selection with the Windows visual style, whatever
// colors are set. To use the user interface's selection colors the rows are drawn
// here, cell by cell, through NM_CUSTOMDRAW, which the dialog subclass answers
// (installed after the dark mode hooks, so it sees the notification first).
// Only done when the UI gave selection colors; otherwise the list keeps the
// Windows selection.
// -----------------------------------------------------------------------------

namespace utag_theme_detail
{
    struct listview_theme
    {
        HWND list = nullptr;
        COLORREF text = 0;
        COLORREF selectionText = 0;
        HBRUSH background = nullptr;
        HBRUSH selection = nullptr;
        HBRUSH band = nullptr; // every second row: a little lighter / darker than the background
        HBRUSH grid = nullptr; // the line between columns

        listview_theme() = default;
        listview_theme(const listview_theme&) = delete;
        listview_theme& operator=(const listview_theme&) = delete;

        ~listview_theme()
        {
            if (background != nullptr)
                DeleteObject(background);
            if (selection != nullptr)
                DeleteObject(selection);
            if (band != nullptr)
                DeleteObject(band);
            if (grid != nullptr)
                DeleteObject(grid);
        }
    };

    inline void draw_listview_cell(const NMLVCUSTOMDRAW& cd, const listview_theme& theme)
    {
        const HWND list = theme.list;
        const int row = static_cast<int>(cd.nmcd.dwItemSpec);
        const int column = cd.iSubItem;
        const HDC dc = cd.nmcd.hdc;

        RECT rc = {};
        rc.top = column;
        rc.left = LVIR_LABEL;
        if (!SendMessageW(list, LVM_GETSUBITEMRECT, static_cast<WPARAM>(row),
            reinterpret_cast<LPARAM>(&rc)))
            rc = cd.nmcd.rc;

        const bool selected =
            (ListView_GetItemState(list, row, LVIS_SELECTED) & LVIS_SELECTED) != 0;

        // Alternate rows are banded; the selection keeps its own color.
        FillRect(dc, &rc, selected ? theme.selection : ((row & 1) ? theme.band : theme.background));

        wchar_t text[512] = {};
        ListView_GetItemText(list, row, column, text, _countof(text));

        const HFONT font = reinterpret_cast<HFONT>(SendMessageW(list, WM_GETFONT, 0, 0));
        const HGDIOBJ old = font != nullptr ? SelectObject(dc, font) : nullptr;

        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, selected ? theme.selectionText : theme.text);

        // Numbers (bitrate, clicks, votes, reliability) are right-aligned columns.
        LVCOLUMNW columnInfo = {};
        columnInfo.mask = LVCF_FMT;
        const bool alignRight = ListView_GetColumn(list, column, &columnInfo) &&
            (columnInfo.fmt & LVCFMT_JUSTIFYMASK) == LVCFMT_RIGHT;

        RECT textRect = rc;
        textRect.left += 6;
        textRect.right -= 4;
        DrawTextW(dc, text, -1, &textRect,
            (alignRight ? DT_RIGHT : DT_LEFT) |
            DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);

        // A thin line at the right edge of every cell: the column lines.
        const RECT line = { rc.right - 1, rc.top, rc.right, rc.bottom };
        FillRect(dc, &line, theme.grid);

        if (old != nullptr)
            SelectObject(dc, old);
    }

    inline LRESULT CALLBACK listview_dialog_proc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp,
        UINT_PTR id, DWORD_PTR data)
    {
        auto* theme = reinterpret_cast<listview_theme*>(data);

        if (msg == WM_NOTIFY)
        {
            const auto* header = reinterpret_cast<const NMHDR*>(lp);
            if (header != nullptr && header->hwndFrom == theme->list &&
                header->code == NM_CUSTOMDRAW)
            {
                const auto* cd = reinterpret_cast<const NMLVCUSTOMDRAW*>(lp);

                switch (cd->nmcd.dwDrawStage)
                {
                case CDDS_PREPAINT:
                    return CDRF_NOTIFYITEMDRAW;

                case CDDS_ITEMPREPAINT:
                    return CDRF_NOTIFYSUBITEMDRAW;

                case CDDS_ITEMPREPAINT | CDDS_SUBITEM:
                    draw_listview_cell(*cd, *theme);
                    return CDRF_SKIPDEFAULT;
                }

                return CDRF_DODEFAULT;
            }
        }
        else if (msg == WM_NCDESTROY)
        {
            RemoveWindowSubclass(dlg, listview_dialog_proc, id);
            delete theme;
        }

        return DefSubclassProc(dlg, msg, wp, lp);
    }
}

// Makes a report-style list view draw in the UI's colors: its selection colors, every
// second row a little lighter (or darker) than the others, and a thin line between the
// columns. When the UI gave no colors (or no selection colors) the list's own colors and the
// system's selection colors are used. Call after the list's colors were set.
inline void utag_theme_listview_attach(HWND dlg, HWND list, const utag_theme& theme)
{
    using namespace utag_theme_detail;

    if (dlg == nullptr || list == nullptr)
        return;

    const COLORREF text = theme.valid ? theme.text : ListView_GetTextColor(list);
    const COLORREF background = theme.valid ? theme.background : ListView_GetBkColor(list);

    COLORREF selectionText = text;
    COLORREF selectionBackground = blend(background, text, 30);

    if (theme.valid && theme.hasSelection)
    {
        selectionText = theme.selectionText;
        selectionBackground = theme.selectionBackground;
    }
    else
    {
        try
        {
            const ui_config_manager::ptr config = ui_config_manager::get();
            selectionText = config->getSysColor(COLOR_HIGHLIGHTTEXT);
            selectionBackground = config->getSysColor(COLOR_HIGHLIGHT);
        }
        catch (...)
        {
            selectionText = GetSysColor(COLOR_HIGHLIGHTTEXT);
            selectionBackground = GetSysColor(COLOR_HIGHLIGHT);
        }
    }

    auto* colors = new listview_theme;
    colors->list = list;
    colors->text = text;
    colors->selectionText = selectionText;
    colors->background = CreateSolidBrush(background);
    colors->selection = CreateSolidBrush(selectionBackground);
    colors->band = CreateSolidBrush(blend(background, text, 6));
    colors->grid = CreateSolidBrush(blend(background, text, 18));

    if (!SetWindowSubclass(dlg, listview_dialog_proc,
        reinterpret_cast<UINT_PTR>(list), reinterpret_cast<DWORD_PTR>(colors)))
    {
        delete colors;
        return;
    }

    InvalidateRect(list, nullptr, TRUE);
}


// -----------------------------------------------------------------------------
// Fitting a pane to the user interface's font
//
// The panes are laid out in dialog units of an 8 pt Segoe UI, but the user interface's
// font can be much larger (Lists font 14 pt, or a high DPI scale), and then single
// lines of text no longer fit the boxes that were sized for the small font: the text
// of the search box, the buttons and the status line is cut off.
//
// utag_theme_fit_pane_to_font runs after the font was given to the pane. It makes each
// text control tall (and each button, check box and label wide) enough for its text in
// the font in use, rearranges the rows above and below the result list to match
// (the gaps between rows stay as designed) and lets the list take the difference,
// so everything stays inside the pane. Controls only grow, never shrink.
// -----------------------------------------------------------------------------

namespace utag_theme_detail
{
    enum class fit_kind { none, edit, combo, push, check, label };

    struct fit_item
    {
        HWND hwnd = nullptr;
        fit_kind kind = fit_kind::none;
        RECT rect = {};        // original, in the pane's client pixels
        int height = 0;        // new height
        int width = 0;         // new width
        int newLeft = 0;
        int newTop = 0;
        bool rowLimitable = false; // an edit/combo that may give up width
    };

    inline fit_kind fit_kind_of(HWND child)
    {
        wchar_t cls[32] = {};
        GetClassNameW(child, cls, _countof(cls));

        const LONG_PTR style = GetWindowLongPtrW(child, GWL_STYLE);

        if (_wcsicmp(cls, L"Edit") == 0)
            return (style & ES_MULTILINE) != 0 ? fit_kind::none : fit_kind::edit;

        if (_wcsicmp(cls, L"ComboBox") == 0)
            return fit_kind::combo;

        if (_wcsicmp(cls, L"Button") == 0)
        {
            switch (style & BS_TYPEMASK)
            {
            case BS_PUSHBUTTON:
            case BS_DEFPUSHBUTTON:
                return fit_kind::push;
            case BS_CHECKBOX:
            case BS_AUTOCHECKBOX:
            case BS_RADIOBUTTON:
            case BS_AUTORADIOBUTTON:
            case BS_3STATE:
            case BS_AUTO3STATE:
                return fit_kind::check;
            default:
                return fit_kind::none; // group boxes, owner-drawn
            }
        }

        if (_wcsicmp(cls, L"Static") == 0)
        {
            const LONG_PTR type = style & SS_TYPEMASK;
            return (type == SS_LEFT || type == SS_CENTER || type == SS_RIGHT || type == SS_LEFTNOWORDWRAP)
                ? fit_kind::label : fit_kind::none;
        }

        return fit_kind::none;
    }

    // Height in pixels of one line of the template's font (8 pt Segoe UI).
    inline int reference_line_height(HDC dc)
    {
        LOGFONTW lf = {};
        lf.lfHeight = -MulDiv(8, GetDeviceCaps(dc, LOGPIXELSY), 72);
        lf.lfWeight = FW_NORMAL;
        lf.lfCharSet = DEFAULT_CHARSET;
        wcscpy_s(lf.lfFaceName, L"Segoe UI");

        const HFONT font = CreateFontIndirectW(&lf);
        if (font == nullptr)
            return 0;

        const HGDIOBJ old = SelectObject(dc, font);
        TEXTMETRICW tm = {};
        GetTextMetricsW(dc, &tm);
        SelectObject(dc, old);
        DeleteObject(font);

        return tm.tmHeight;
    }
}

inline void utag_theme_fit_pane_to_font(HWND dlg, int listId)
{
    using namespace utag_theme_detail;

    const HWND list = dlg != nullptr ? GetDlgItem(dlg, listId) : nullptr;

    // The font is read from the list (and every other control), not from the dialog: a dialog
    // box does not reliably hand out the font that was given to it afterwards, but keeps
    // answering with the font of its template (8 pt Segoe UI). Measuring that would size the
    // boxes and buttons for the small font while their text is drawn in the user interface's
    // (larger, or DPI-scaled) font, and the text would be cut off.
    HFONT font = list != nullptr ? reinterpret_cast<HFONT>(SendMessageW(list, WM_GETFONT, 0, 0)) : nullptr;
    if (font == nullptr && dlg != nullptr)
        font = reinterpret_cast<HFONT>(SendMessageW(dlg, WM_GETFONT, 0, 0));

    if (list == nullptr || font == nullptr)
        return;

    const HDC dc = GetDC(dlg);
    if (dc == nullptr)
        return;

    const HGDIOBJ oldFont = SelectObject(dc, font);

    TEXTMETRICW tm = {};
    GetTextMetricsW(dc, &tm);

    const int refLine = (std::max)(reference_line_height(dc), 1);
    const int checkGlyph = GetSystemMetrics(SM_CXMENUCHECK) + 10;

    RECT client = {};
    GetClientRect(dlg, &client);

    const auto rect_of = [&](HWND child)
    {
        RECT r = {};
        GetWindowRect(child, &r);
        MapWindowPoints(nullptr, dlg, reinterpret_cast<POINT*>(&r), 2);
        return r;
    };

    const auto text_width = [&](HWND child)
    {
        wchar_t text[256] = {};
        GetWindowTextW(child, text, _countof(text));

        SIZE extent = {};
        GetTextExtentPoint32W(dc, text, static_cast<int>(wcslen(text)), &extent);
        return static_cast<int>(extent.cx);
    };

    const RECT listRect = rect_of(list);

    std::vector<fit_item> top, bottom;

    for (HWND child = GetWindow(dlg, GW_CHILD); child != nullptr; child = GetWindow(child, GW_HWNDNEXT))
    {
        if (child == list)
            continue;

        fit_item item;
        item.hwnd = child;
        item.kind = fit_kind_of(child);
        item.rect = rect_of(child);

        if (item.kind == fit_kind::none)
            continue;

        const int origHeight = item.rect.bottom - item.rect.top;
        const int origWidth = item.rect.right - item.rect.left;

        int needHeight = origHeight;
        int needWidth = origWidth;

        switch (item.kind)
        {
        case fit_kind::edit:
        case fit_kind::combo:
            needHeight = tm.tmHeight + 8;
            item.rowLimitable = true;
            break;

        case fit_kind::push:
            needHeight = tm.tmHeight + 10;
            needWidth = text_width(child) + tm.tmAveCharWidth * 3 + 6;
            break;

        case fit_kind::check:
            needHeight = tm.tmHeight + 2;
            needWidth = text_width(child) + checkGlyph;
            break;

        case fit_kind::label:
        {
            const int lines = (std::max)(1, (origHeight + refLine / 2) / refLine);
            needHeight = lines * tm.tmHeight + 2;

            // Short single-line labels are widened to their text; long, wrapping or
            // still empty ones (title, status) keep the width they were given.
            if (lines == 1 && GetWindowTextLengthW(child) > 0 && origWidth < client.right / 2)
                needWidth = text_width(child) + 4;
            break;
        }

        default:
            break;
        }

        item.height = (std::max)(origHeight, needHeight);
        item.width = (std::max)(origWidth, needWidth);

        if (item.rect.top < listRect.top)
            top.push_back(item);
        else if (item.rect.top >= listRect.bottom)
            bottom.push_back(item);
    }

    // Rows: controls that overlap vertically.
    struct fit_row
    {
        std::vector<fit_item*> items;
        int origTop = 0, origBottom = 0, origRight = 0;
        int newTop = 0, newHeight = 0;
    };

    const auto make_rows = [](std::vector<fit_item>& group)
    {
        std::vector<fit_item*> order;
        for (fit_item& item : group)
            order.push_back(&item);

        std::sort(order.begin(), order.end(), [](const fit_item* a, const fit_item* b)
        {
            return a->rect.top != b->rect.top ? a->rect.top < b->rect.top : a->rect.left < b->rect.left;
        });

        std::vector<fit_row> rows;

        for (fit_item* item : order)
        {
            if (rows.empty() || item->rect.top >= rows.back().origBottom)
            {
                fit_row row;
                row.origTop = item->rect.top;
                row.origBottom = item->rect.bottom;
                rows.push_back(row);
            }

            fit_row& row = rows.back();
            row.items.push_back(item);
            row.origBottom = (std::max)(row.origBottom, static_cast<int>(item->rect.bottom));
            row.origRight = (std::max)(row.origRight, static_cast<int>(item->rect.right));
        }

        for (fit_row& row : rows)
        {
            row.newHeight = row.origBottom - row.origTop;

            for (const fit_item* item : row.items)
                row.newHeight = (std::max)(row.newHeight, item->height);
        }

        return rows;
    };

    std::vector<fit_row> topRows = make_rows(top);
    std::vector<fit_row> bottomRows = make_rows(bottom);

    // Vertical positions: the rows above the list stack downward, those below it stack
    // upward from the pane's bottom edge; the gaps between rows stay as they were.
    for (size_t i = 0; i < topRows.size(); ++i)
    {
        topRows[i].newTop = i == 0 ? topRows[i].origTop
            : topRows[i - 1].newTop + topRows[i - 1].newHeight + (topRows[i].origTop - topRows[i - 1].origBottom);
    }

    std::vector<int> bottomNewBottom(bottomRows.size());
    for (size_t k = bottomRows.size(); k-- > 0;)
    {
        const int newBottom = k + 1 == bottomRows.size() ? bottomRows[k].origBottom
            : bottomRows[k + 1].newTop - (bottomRows[k + 1].origTop - bottomRows[k].origBottom);

        bottomRows[k].newTop = newBottom - bottomRows[k].newHeight;
        bottomNewBottom[k] = newBottom;
    }

    // Horizontal: each box takes the width its text needs, the boxes after it move over,
    // and a row that grew past its old right edge takes the excess from its widest edit.
    const auto place_row = [&](fit_row& row)
    {
        std::sort(row.items.begin(), row.items.end(),
            [](const fit_item* a, const fit_item* b) { return a->rect.left < b->rect.left; });

        int previousNewRight = 0;
        int previousOrigRight = 0;

        for (size_t i = 0; i < row.items.size(); ++i)
        {
            fit_item* item = row.items[i];

            item->newLeft = i == 0 ? item->rect.left
                : previousNewRight + (item->rect.left - previousOrigRight);

            previousNewRight = item->newLeft + item->width;
            previousOrigRight = item->rect.right;
        }

        const int excess = previousNewRight - row.origRight;

        if (excess > 0)
        {
            size_t widest = row.items.size();

            for (size_t i = 0; i < row.items.size(); ++i)
            {
                const fit_item* item = row.items[i];

                if (item->rowLimitable && item->width > excess + tm.tmAveCharWidth * 6 &&
                    (widest == row.items.size() || item->width > row.items[widest]->width))
                    widest = i;
            }

            if (widest != row.items.size())
            {
                row.items[widest]->width -= excess;

                for (size_t i = widest + 1; i < row.items.size(); ++i)
                    row.items[i]->newLeft -= excess;
            }
        }
    };

    for (fit_row& row : topRows)
        place_row(row);
    for (fit_row& row : bottomRows)
        place_row(row);

    const auto apply_row = [&](const fit_row& row)
    {
        for (const fit_item* item : row.items)
        {
            const int top = row.newTop + (row.newHeight - item->height) / 2;

            if (item->kind == fit_kind::combo)
            {
                // The window height of a drop-down box also sets how tall its list drops.
                SendMessageW(item->hwnd, CB_SETITEMHEIGHT, static_cast<WPARAM>(-1),
                    (std::max)(item->height - 6, 8));
                SetWindowPos(item->hwnd, nullptr, item->newLeft, top, item->width,
                    item->height + tm.tmHeight * 10, SWP_NOZORDER | SWP_NOACTIVATE);
            }
            else
            {
                SetWindowPos(item->hwnd, nullptr, item->newLeft, top, item->width, item->height,
                    SWP_NOZORDER | SWP_NOACTIVATE);
            }
        }
    };

    for (const fit_row& row : topRows)
        apply_row(row);
    for (const fit_row& row : bottomRows)
        apply_row(row);

    // The list takes what is left between the rows.
    int listTop = listRect.top;
    int listBottom = listRect.bottom;

    if (!topRows.empty())
        listTop = topRows.back().newTop + topRows.back().newHeight + (listRect.top - topRows.back().origBottom);

    if (!bottomRows.empty())
        listBottom = bottomRows.front().newTop - (bottomRows.front().origTop - listRect.bottom);

    if (listBottom - listTop < 60)
        listBottom = listTop + 60;

    SetWindowPos(list, nullptr, listRect.left, listTop, listRect.right - listRect.left,
        listBottom - listTop, SWP_NOZORDER | SWP_NOACTIVATE);

    SelectObject(dc, oldFont);
    ReleaseDC(dlg, dc);
    InvalidateRect(dlg, nullptr, TRUE);
}

// The height the tab strip needs for its tabs in the font it has now (at least `current`).
inline int utag_theme_tab_strip_height(HWND tab, int current)
{
    RECT item = {};

    if (tab == nullptr || TabCtrl_GetItemCount(tab) <= 0 || !TabCtrl_GetItemRect(tab, 0, &item))
        return current;

    return (std::max)(current, static_cast<int>(item.bottom) + 4);
}

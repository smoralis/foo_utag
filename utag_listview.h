#pragma once

// -----------------------------------------------------------------------------
// The result table of the Search window tabs.
//
// Every tab shows its stations in a report-style ListView with columns, like the
// All tab: a header, full-row selection, the user interface's colors, selection
// colors and font (utag_theme.h), and a dark header when the player is in dark
// mode. utag_listview_create makes and themes one; the other functions are small
// helpers so a tab does not have to talk to the control message by message.
//
// Create the list after the dark mode hooks were added to the dialog, so the hooks
// never touch it (the same order the All tab uses).
// -----------------------------------------------------------------------------

#include "utag_theme.h"

#include <commctrl.h>
#include <uxtheme.h>
#include <algorithm>
#include <cstdlib>
#include <string>
#include <vector>

struct utag_lv_column
{
    const wchar_t* title;
    int width;  // dialog units
    bool right; // right-aligned (numbers)
};

namespace utag_lv_detail
{
    // Same method as the Station logo window: ask the dialog what color it gives
    // static text; light text means a dark dialog.
    inline bool dialog_is_dark(HWND dlg)
    {
        HWND label = nullptr;

        for (HWND child = GetWindow(dlg, GW_CHILD); child != nullptr;
            child = GetWindow(child, GW_HWNDNEXT))
        {
            wchar_t cls[16] = {};
            GetClassNameW(child, cls, _countof(cls));

            if (_wcsicmp(cls, L"Static") == 0)
            {
                label = child;
                break;
            }
        }

        if (label == nullptr)
            return false;

        const HDC dc = GetDC(dlg);
        if (dc == nullptr)
            return false;

        SendMessageW(dlg, WM_CTLCOLORSTATIC, reinterpret_cast<WPARAM>(dc),
            reinterpret_cast<LPARAM>(label));

        const COLORREF text = GetTextColor(dc);
        ReleaseDC(dlg, dc);

        const int luminance =
            (GetRValue(text) * 299 + GetGValue(text) * 587 + GetBValue(text) * 114) / 1000;

        return luminance > 128;
    }

    // Paints the header in dark colors (its visual style alone leaves it light).
    inline LRESULT CALLBACK dark_header_subclass(
        HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR data)
    {
        if (msg == WM_NOTIFY)
        {
            const NMHDR* notification = reinterpret_cast<const NMHDR*>(lp);

            if (notification != nullptr && notification->code == NM_CUSTOMDRAW)
            {
                auto* draw = reinterpret_cast<NMCUSTOMDRAW*>(lp);

                switch (draw->dwDrawStage)
                {
                case CDDS_PREPAINT:
                    return CDRF_NOTIFYITEMDRAW;

                case CDDS_ITEMPREPAINT:
                {
                    const bool selected = (draw->uItemState & CDIS_SELECTED) != 0;

                    const COLORREF background = selected ? RGB(64, 64, 64) : RGB(45, 45, 45);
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

                    Header_GetItem(notification->hwndFrom,
                        static_cast<int>(draw->dwItemSpec), &headerItem);

                    const bool sortUp = (headerItem.fmt & HDF_SORTUP) != 0;
                    const bool sortDown = (headerItem.fmt & HDF_SORTDOWN) != 0;

                    const HFONT font = reinterpret_cast<HFONT>(
                        SendMessageW(notification->hwndFrom, WM_GETFONT, 0, 0));
                    const HGDIOBJ oldFont = font != nullptr ? SelectObject(dc, font) : nullptr;

                    RECT textRect = rect;
                    textRect.left += 6;
                    textRect.right -= (sortUp || sortDown) ? 20 : 4;

                    // Right-aligned columns (numbers) have their header text on the right too.
                    const bool alignRight = (headerItem.fmt & HDF_JUSTIFYMASK) == HDF_RIGHT;

                    DrawTextW(dc, text, -1, &textRect,
                        (alignRight ? DT_RIGHT : DT_LEFT) |
                        DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

                    if (oldFont != nullptr)
                        SelectObject(dc, oldFont);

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

    inline void apply_list_theme(HWND list, bool dark, const utag_theme& theme)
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

            const COLORREF background = theme.valid ? theme.background : GetSysColor(COLOR_WINDOW);

            ListView_SetBkColor(list, background);
            ListView_SetTextBkColor(list, background);
            ListView_SetTextColor(list, theme.valid ? theme.text : GetSysColor(COLOR_WINDOWTEXT));
        }
    }
}

// ---- showing and hiding columns -------------------------------------------------------

// A hidden column keeps its place and index (so sorting and the row data stay as they
// are); it just has width 0. Right-clicking the header opens a menu with a check mark
// for each column. The saved widths hold 0 for a hidden column.

namespace utag_lv_detail
{
    struct column_menu_data
    {
        HWND list = nullptr;
        std::vector<int> restore; // width (pixels) a hidden column comes back with
    };

    inline void toggle_column(column_menu_data& data, int index)
    {
        const HWND list = data.list;
        const int count = Header_GetItemCount(ListView_GetHeader(list));

        if (index < 0 || index >= count)
            return;

        if (static_cast<int>(data.restore.size()) < count)
            data.restore.resize(static_cast<size_t>(count), 80);

        const int width = ListView_GetColumnWidth(list, index);

        if (width > 0)
        {
            if (width >= 10)
                data.restore[static_cast<size_t>(index)] = width;

            ListView_SetColumnWidth(list, index, 0);
        }
        else
        {
            const int back = data.restore[static_cast<size_t>(index)];
            ListView_SetColumnWidth(list, index, back >= 10 ? back : 80);
        }
    }

    inline void show_column_menu(column_menu_data& data, POINT screen)
    {
        const HWND list = data.list;
        const HWND header = list != nullptr ? ListView_GetHeader(list) : nullptr;
        const int count = header != nullptr ? Header_GetItemCount(header) : 0;

        if (count <= 0)
            return;

        int visible = 0;

        for (int i = 0; i < count; ++i)
        {
            if (ListView_GetColumnWidth(list, i) > 0)
                ++visible;
        }

        const HMENU menu = CreatePopupMenu();

        if (menu == nullptr)
            return;

        for (int i = 0; i < count; ++i)
        {
            wchar_t title[128] = {};

            LVCOLUMNW column = {};
            column.mask = LVCF_TEXT;
            column.pszText = title;
            column.cchTextMax = _countof(title);
            ListView_GetColumn(list, i, &column);

            const bool shown = ListView_GetColumnWidth(list, i) > 0;

            // The last visible column cannot be hidden: the table would be empty.
            UINT flags = MF_STRING;

            if (shown)
                flags |= MF_CHECKED;

            if (shown && visible <= 1)
                flags |= MF_GRAYED;

            AppendMenuW(menu, flags, static_cast<UINT_PTR>(i + 1), title);
        }

        const UINT command = static_cast<UINT>(TrackPopupMenu(menu,
            TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_LEFTALIGN | TPM_TOPALIGN,
            screen.x, screen.y, 0, list, nullptr));

        DestroyMenu(menu);

        if (command != 0)
            toggle_column(data, static_cast<int>(command) - 1);
    }

    // On the header: a right-click opens the column menu.
    inline LRESULT CALLBACK column_menu_subclass(
        HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR refData)
    {
        auto* data = reinterpret_cast<column_menu_data*>(refData);

        if (msg == WM_CONTEXTMENU && data != nullptr)
        {
            POINT screen = { static_cast<short>(LOWORD(lp)), static_cast<short>(HIWORD(lp)) };

            if (lp == -1) // from the keyboard
                GetCursorPos(&screen);

            show_column_menu(*data, screen);
            return 0;
        }

        if (msg == WM_NCDESTROY)
        {
            RemoveWindowSubclass(hwnd, column_menu_subclass, id);
            delete data;
        }

        return DefSubclassProc(hwnd, msg, wp, lp);
    }
}

// Adds the right-click show/hide menu to the header of the table. `defaultWidths` are the
// widths (pixels) a column comes back with when shown again after it was hidden when the
// table was opened; without them, the widths the columns have now (or 80) are used.
inline void utag_listview_enable_column_menu(HWND list, const std::vector<int>& defaultWidths = {})
{
    const HWND header = list != nullptr ? ListView_GetHeader(list) : nullptr;

    if (header == nullptr)
        return;

    auto* data = new utag_lv_detail::column_menu_data();
    data->list = list;

    const int count = Header_GetItemCount(header);

    for (int i = 0; i < count; ++i)
    {
        int width = static_cast<size_t>(i) < defaultWidths.size() ? defaultWidths[static_cast<size_t>(i)] : 0;

        if (width < 10)
            width = ListView_GetColumnWidth(list, i);

        data->restore.push_back(width >= 10 ? width : 80);
    }

    if (!SetWindowSubclass(header, utag_lv_detail::column_menu_subclass, 3,
        reinterpret_cast<DWORD_PTR>(data)))
    {
        delete data;
    }
}

// ---- saved column widths ------------------------------------------------------------

// "w0,w1,..." (pixels; 0 = hidden column) -> the table's columns, when the text holds one
// width for each.
inline void utag_listview_apply_widths(HWND list, const char* text)
{
    if (list == nullptr || text == nullptr || *text == 0)
        return;

    const HWND header = ListView_GetHeader(list);
    const int count = header != nullptr ? Header_GetItemCount(header) : 0;

    std::vector<int> widths;
    const char* p = text;

    while (*p != 0 && static_cast<int>(widths.size()) < count)
    {
        char* end = nullptr;
        const long value = strtol(p, &end, 10);

        if (end == p || value < 0 || (value > 0 && value < 10) || value > 3000)
            return;

        widths.push_back(static_cast<int>(value));
        p = end;

        if (*p == ',')
            ++p;
    }

    if (static_cast<int>(widths.size()) != count)
        return;

    // Never open a table with every column hidden.
    if (std::all_of(widths.begin(), widths.end(), [](int w) { return w == 0; }))
        return;

    for (int i = 0; i < count; ++i)
        ListView_SetColumnWidth(list, i, widths[static_cast<size_t>(i)]);
}

// The widths of the table's columns as "w0,w1,..."; empty when they cannot be read.
inline std::string utag_listview_widths_text(HWND list)
{
    const HWND header = list != nullptr ? ListView_GetHeader(list) : nullptr;
    const int count = header != nullptr ? Header_GetItemCount(header) : 0;

    std::string text;
    bool usable = false;

    for (int i = 0; i < count; ++i)
    {
        int width = ListView_GetColumnWidth(list, i);

        // A hidden column (width 0) is saved as 0. One dragged to a thin sliver is saved
        // as 10, which they can drag open again.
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

    return usable ? text : std::string(); // no column has a width: already torn down
}

// ---- sorting by a column header -----------------------------------------------------

struct utag_sort_state
{
    int column = -1; // -1: in the order the rows were loaded
    bool ascending = true;
};

// A click on a header: the same column reverses the order, another column starts ascending.
inline void utag_sort_click(utag_sort_state& state, int column)
{
    if (column == state.column)
        state.ascending = !state.ascending;
    else
    {
        state.column = column;
        state.ascending = true;
    }
}

// Arrow on the header of the sorted column (none when nothing is sorted).
inline void utag_listview_show_sort(HWND list, const utag_sort_state& state)
{
    const HWND header = list != nullptr ? ListView_GetHeader(list) : nullptr;

    if (header == nullptr)
        return;

    const int count = Header_GetItemCount(header);

    for (int i = 0; i < count; ++i)
    {
        HDITEMW item = {};
        item.mask = HDI_FORMAT;

        if (!Header_GetItem(header, i, &item))
            continue;

        item.fmt &= ~(HDF_SORTUP | HDF_SORTDOWN);

        if (i == state.column)
            item.fmt |= state.ascending ? HDF_SORTUP : HDF_SORTDOWN;

        Header_SetItem(header, i, &item);
    }
}

// Stable-sorts the rows for which `sortable(row)` is true by compare(a, b, column)
// (<0, 0, >0); the other rows (menu lines, notes) stay where they are. Returns
// order[new position] = old position, for moving the selection along.
template <class Row, class Sortable, class Compare>
std::vector<size_t> utag_sort_rows(std::vector<Row>& rows, const utag_sort_state& state,
    Sortable sortable, Compare compare)
{
    std::vector<size_t> order(rows.size());

    for (size_t i = 0; i < order.size(); ++i)
        order[i] = i;

    if (state.column < 0)
        return order;

    std::vector<size_t> slots;

    for (size_t i = 0; i < rows.size(); ++i)
    {
        if (sortable(rows[i]))
            slots.push_back(i);
    }

    std::vector<size_t> sorted = slots;

    std::stable_sort(sorted.begin(), sorted.end(),
        [&](size_t x, size_t y)
        {
            int result = compare(rows[x], rows[y], state.column);

            if (!state.ascending)
                result = -result;

            return result < 0;
        });

    for (size_t k = 0; k < slots.size(); ++k)
        order[slots[k]] = sorted[k];

    std::vector<Row> result;
    result.reserve(rows.size());

    for (const size_t index : order)
        result.push_back(std::move(rows[index]));

    rows = std::move(result);
    return order;
}

// Selects the given rows (indexes) of the table.
inline void utag_listview_select(HWND list, const std::vector<int>& indexes)
{
    for (const int index : indexes)
        ListView_SetItemState(list, index, LVIS_SELECTED, LVIS_SELECTED);
}

// ---- live filter (search box narrows the list as you type) ---------------------------------

// Splits already lower-cased filter text into words; a row must contain all of them.
inline std::vector<std::string> utag_filter_terms(const std::string& lowerText)
{
    std::vector<std::string> terms;
    size_t i = 0;

    while (i < lowerText.size())
    {
        while (i < lowerText.size() && (lowerText[i] == ' ' || lowerText[i] == '\t'))
            ++i;

        const size_t start = i;
        while (i < lowerText.size() && lowerText[i] != ' ' && lowerText[i] != '\t')
            ++i;

        if (i > start)
            terms.push_back(lowerText.substr(start, i - start));
    }

    return terms;
}

// True when the lower-cased text contains every term (no terms: always true).
inline bool utag_filter_match(const std::string& lowerHaystack,
    const std::vector<std::string>& terms)
{
    for (const std::string& term : terms)
    {
        if (lowerHaystack.find(term) == std::string::npos)
            return false;
    }

    return true;
}

// Rows of the table that show one of the given entries. `view` maps row -> entry index.
inline std::vector<int> utag_rows_of_entries(const std::vector<size_t>& view,
    const std::vector<int>& entries)
{
    std::vector<int> rows;

    for (size_t row = 0; row < view.size(); ++row)
    {
        if (std::find(entries.begin(), entries.end(), static_cast<int>(view[row])) != entries.end())
            rows.push_back(static_cast<int>(row));
    }

    return rows;
}

// Creates, fills the columns of and themes the result table. Position and size are
// in dialog units. Call after the dark mode hooks were added to `dlg`.
inline HWND utag_listview_create(HWND dlg, int id, int x, int y, int cx, int cy,
    const utag_lv_column* columns, int count, const char* savedWidths = nullptr)
{
    INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_LISTVIEW_CLASSES };
    InitCommonControlsEx(&icc);

    RECT bounds = { x, y, x + cx, y + cy };
    MapDialogRect(dlg, &bounds);

    const HWND list = CreateWindowExW(
        WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | LVS_REPORT | LVS_SHOWSELALWAYS,
        bounds.left, bounds.top, bounds.right - bounds.left, bounds.bottom - bounds.top,
        dlg, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
        core_api::get_my_instance(), nullptr);

    if (list == nullptr)
        return nullptr;

    SendMessageW(list, WM_SETFONT, SendMessageW(dlg, WM_GETFONT, 0, 0), TRUE);

    ListView_SetExtendedListViewStyle(list,
        LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_LABELTIP);

    for (int i = 0; i < count; ++i)
    {
        RECT columnBounds = { 0, 0, columns[i].width, 0 };
        MapDialogRect(dlg, &columnBounds);

        LVCOLUMNW column = {};
        column.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_FMT;
        column.fmt = columns[i].right ? LVCFMT_RIGHT : LVCFMT_LEFT;
        column.pszText = const_cast<wchar_t*>(columns[i].title);
        column.cx = columnBounds.right;

        ListView_InsertColumn(list, i, &column);
    }

    // Right-click on the header: show or hide columns. Hidden columns come back with the
    // widths they were created with.
    {
        std::vector<int> defaults;

        for (int i = 0; i < count; ++i)
        {
            RECT columnBounds = { 0, 0, columns[i].width, 0 };
            MapDialogRect(dlg, &columnBounds);
            defaults.push_back(columnBounds.right);
        }

        utag_listview_enable_column_menu(list, defaults);
    }

    // Column widths (and hidden columns) saved when the tab was last closed (ignored if
    // they do not fit).
    utag_listview_apply_widths(list, savedWidths);

    // Colors, selection colors and list font of the user interface (DUI / CUI); the
    // same font goes to every other control of the tab.
    const utag_theme theme = utag_get_theme();
    utag_theme_apply_font(list, theme);
    utag_theme_apply_font_to_dialog(dlg, theme);
    utag_lv_detail::apply_list_theme(list,
        theme.valid ? utag_theme_is_dark(theme) : utag_lv_detail::dialog_is_dark(dlg), theme);
    utag_theme_listview_attach(dlg, list, theme);

    // Make the pane's boxes and buttons fit the font in use (large fonts, high DPI).
    utag_theme_fit_pane_to_font(dlg, id);

    return list;
}

inline void utag_listview_clear(HWND list)
{
    ListView_DeleteAllItems(list);
}

// Adds a row; cells[0] is the first column. Returns the new row's index.
inline int utag_listview_append(HWND list, const std::vector<std::wstring>& cells)
{
    LVITEMW item = {};
    item.mask = LVIF_TEXT;
    item.iItem = ListView_GetItemCount(list);
    item.iSubItem = 0;
    item.pszText = const_cast<wchar_t*>(cells.empty() ? L"" : cells[0].c_str());

    const int index = ListView_InsertItem(list, &item);

    if (index >= 0)
    {
        for (size_t column = 1; column < cells.size(); ++column)
        {
            ListView_SetItemText(list, index, static_cast<int>(column),
                const_cast<wchar_t*>(cells[column].c_str()));
        }
    }

    return index;
}

// Indexes of the selected rows, ascending.
inline std::vector<int> utag_listview_selected(HWND list)
{
    std::vector<int> result;

    int index = -1;
    while ((index = ListView_GetNextItem(list, index, LVNI_SELECTED)) != -1)
        result.push_back(index);

    return result;
}

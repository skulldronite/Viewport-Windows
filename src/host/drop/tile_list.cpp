#include "host/drop/tile_list.hpp"

#include <windows.h>

#include <commctrl.h>
#include <windowsx.h>

#include <wil/resource.h>

#include <bit>
#include <cstddef>
#include <string>

#include "host/drop/tile_items.hpp"
#include "ui/controls.hpp"
#include "ui/theme.hpp"

namespace viewport::host::drop {

namespace {

constexpr int k_row_height = 24; ///< Device-independent pixels, as are the two below.
constexpr int k_padding = 6;
constexpr int k_cross_width = 28;

void draw_text(HDC device, const std::wstring& text, RECT area, UINT format) noexcept {
    DrawTextW(
        device,
        text.c_str(),
        static_cast<int>(text.size()),
        &area,
        format | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX
    );
}

} // namespace

void TileList::create(HWND parent, int id) {
    constexpr DWORD k_style = LBS_NODATA | LBS_OWNERDRAWFIXED | LBS_NOINTEGRALHEIGHT
                              | LBS_WANTKEYBOARDINPUT | WS_VSCROLL | WS_BORDER | WS_TABSTOP;
    m_list = ui::create_control(parent, L"LISTBOX", "", k_style, id);
    SetWindowSubclass(m_list, &TileList::procedure, 1, std::bit_cast<DWORD_PTR>(this));
}

int TileList::scaled(int dips) const noexcept {
    return MulDiv(dips, static_cast<int>(m_dpi), USER_DEFAULT_SCREEN_DPI);
}

void TileList::set_dpi(UINT dpi) noexcept {
    m_dpi = dpi;
    SendMessageW(m_list, LB_SETITEMHEIGHT, 0, scaled(k_row_height));
}

void TileList::refresh() noexcept {
    const LRESULT top = SendMessageW(m_list, LB_GETTOPINDEX, 0, 0);
    const LRESULT chosen = SendMessageW(m_list, LB_GETCURSEL, 0, 0);
    SetWindowRedraw(m_list, FALSE);
    SendMessageW(m_list, LB_SETCOUNT, m_items.items().size(), 0);
    SendMessageW(m_list, LB_SETTOPINDEX, static_cast<WPARAM>(top), 0);
    SendMessageW(m_list, LB_SETCURSEL, static_cast<WPARAM>(chosen), 0);
    SetWindowRedraw(m_list, TRUE);
    InvalidateRect(m_list, nullptr, TRUE);
}

std::size_t TileList::selected() const noexcept {
    const LRESULT chosen = SendMessageW(m_list, LB_GETCURSEL, 0, 0);
    return chosen < 0 ? m_items.items().size() : static_cast<std::size_t>(chosen);
}

void TileList::draw(const DRAWITEMSTRUCT& item) const {
    if (item.itemID >= m_items.items().size()) {
        return;
    }
    const Item& row = m_items.items().at(item.itemID);
    const ui::theme::ListColours colours = ui::theme::list_colours();
    const bool chosen = (item.itemState & ODS_SELECTED) != 0;
    const wil::unique_hbrush back{CreateSolidBrush(chosen ? colours.selected : colours.back)};
    FillRect(item.hDC, &item.rcItem, back.get());
    SetBkMode(item.hDC, TRANSPARENT);
    const int pad = scaled(k_padding);

    RECT cross = item.rcItem;
    cross.left = cross.right - scaled(k_cross_width);
    SetTextColor(item.hDC, chosen ? colours.selected_text : colours.muted);
    draw_text(item.hDC, L"\u00D7", cross, DT_CENTER); // a multiplication sign

    const std::wstring size = describe(row);
    RECT measured{};
    DrawTextW(item.hDC, size.c_str(), -1, &measured, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
    RECT right = item.rcItem;
    right.right = cross.left;
    right.left = right.right - measured.right;
    draw_text(item.hDC, size, right, DT_RIGHT);

    RECT name = item.rcItem;
    name.left += pad;
    name.right = right.left - pad;
    SetTextColor(item.hDC, chosen ? colours.selected_text : colours.text);
    draw_text(item.hDC, row.path.filename().native(), name, DT_END_ELLIPSIS);
}

bool TileList::clicked(POINT at) const {
    const LRESULT hit = SendMessageW(m_list, LB_ITEMFROMPOINT, 0, MAKELPARAM(at.x, at.y));
    RECT client{};
    GetClientRect(m_list, &client);
    RECT row{};
    RECT* const row_out = &row;
    const auto index = static_cast<std::size_t>(LOWORD(hit));
    if (HIWORD(hit) != 0 || index >= m_items.items().size()
        || SendMessageW(m_list, LB_GETITEMRECT, index, std::bit_cast<LPARAM>(row_out)) == LB_ERR
        || PtInRect(&row, at) == FALSE || at.x < client.right - scaled(k_cross_width)) {
        return false;
    }
    m_remove(index);
    return true;
}

LRESULT CALLBACK TileList::procedure(
    HWND list, UINT message, WPARAM wparam, LPARAM lparam, UINT_PTR id, DWORD_PTR self
) {
    if (message == WM_NCDESTROY) {
        RemoveWindowSubclass(list, &TileList::procedure, id);
    } else if (message == WM_LBUTTONDOWN || message == WM_LBUTTONDBLCLK) {
        const auto* const owner = std::bit_cast<const TileList*>(self);
        if (owner->clicked({.x = GET_X_LPARAM(lparam), .y = GET_Y_LPARAM(lparam)})) {
            return 0;
        }
    }
    return DefSubclassProc(list, message, wparam, lparam);
}

} // namespace viewport::host::drop

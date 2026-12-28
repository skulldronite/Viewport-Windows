#include "host/drop/log_list.hpp"

#include <windows.h>

#include <commctrl.h>
#include <windowsx.h>

#include <wil/resource.h>

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <string>

#include "host/drop/tile_items.hpp"
#include "ui/controls.hpp"
#include "ui/theme.hpp"

namespace viewport::host::drop {

namespace {

// Device-independent pixels.
constexpr int k_row_height = 24;
constexpr int k_padding = 6;
constexpr int k_arrow_width = 16; ///< Also how far each folder's content is indented.
constexpr int k_size_width = 140;
constexpr int k_time_width = 56;
constexpr int k_result_width = 70;

void draw_text(HDC device, const std::wstring& text, RECT area, UINT format) noexcept {
    DrawTextW(
        device,
        text.c_str(),
        static_cast<int>(text.size()),
        &area,
        format | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX
    );
}

[[nodiscard]] const wchar_t* result_of(TileState state) noexcept {
    switch (state) {
        case TileState::Saved:
            return L"Sent";
        case TileState::Cancelled:
            return L"Cancelled";
        case TileState::Failed:
            return L"Failed";
        case TileState::Sending:
            break;
    }
    return L"Sending\u2026";
}

[[nodiscard]] std::wstring size_of(const LogRow& row) {
    if (!row.sized) {
        return L"\u2014";
    }
    return describe({
        .path = {},
        .size = {.bytes = row.size, .files = row.files, .folder = row.folder},
        .measured = true,
    });
}

} // namespace

std::wstring time_of(std::uint64_t filetime) {
    const FILETIME sent{
        .dwLowDateTime = static_cast<DWORD>(filetime),
        .dwHighDateTime = static_cast<DWORD>(filetime >> 32U),
    };
    SYSTEMTIME utc{};
    SYSTEMTIME local{};
    std::array<wchar_t, 32> text{};
    if (FileTimeToSystemTime(&sent, &utc) == FALSE
        || SystemTimeToTzSpecificLocalTime(nullptr, &utc, &local) == FALSE
        || GetTimeFormatEx(
               LOCALE_NAME_USER_DEFAULT,
               TIME_NOSECONDS,
               &local,
               nullptr,
               text.data(),
               static_cast<int>(text.size())
           ) == 0) {
        return {};
    }
    return text.data();
}

void LogList::create(HWND parent, int id) {
    constexpr DWORD k_style = LBS_NODATA | LBS_OWNERDRAWFIXED | LBS_NOINTEGRALHEIGHT
                              | LBS_WANTKEYBOARDINPUT | LBS_NOTIFY | WS_VSCROLL | WS_BORDER
                              | WS_TABSTOP;
    m_list = ui::create_control(parent, L"LISTBOX", "", k_style, id);
    SetWindowSubclass(m_list, &LogList::procedure, 1, std::bit_cast<DWORD_PTR>(this));
}

int LogList::scaled(int dips) const noexcept {
    return MulDiv(dips, static_cast<int>(m_dpi), USER_DEFAULT_SCREEN_DPI);
}

void LogList::set_dpi(UINT dpi) noexcept {
    m_dpi = dpi;
    SendMessageW(m_list, LB_SETITEMHEIGHT, 0, scaled(k_row_height));
}

void LogList::refresh() noexcept {
    const LRESULT top = SendMessageW(m_list, LB_GETTOPINDEX, 0, 0);
    const LRESULT chosen = SendMessageW(m_list, LB_GETCURSEL, 0, 0);
    SetWindowRedraw(m_list, FALSE);
    SendMessageW(m_list, LB_SETCOUNT, m_tree->shown().size(), 0);
    SendMessageW(m_list, LB_SETTOPINDEX, static_cast<WPARAM>(top), 0);
    SendMessageW(m_list, LB_SETCURSEL, static_cast<WPARAM>(chosen), 0);
    SetWindowRedraw(m_list, TRUE);
    InvalidateRect(m_list, nullptr, TRUE);
}

std::size_t LogList::selected() const noexcept {
    const LRESULT chosen = SendMessageW(m_list, LB_GETCURSEL, 0, 0);
    return chosen < 0 ? m_tree->shown().size() : static_cast<std::size_t>(chosen);
}

void LogList::draw(const DRAWITEMSTRUCT& item) const {
    if (item.itemID >= m_tree->shown().size()) {
        return;
    }
    const LogTree::Shown& shown = m_tree->shown().at(item.itemID);
    const ui::theme::ListColours colours = ui::theme::list_colours();
    const bool chosen = (item.itemState & ODS_SELECTED) != 0;
    const wil::unique_hbrush back{CreateSolidBrush(chosen ? colours.selected : colours.back)};
    FillRect(item.hDC, &item.rcItem, back.get());
    SetBkMode(item.hDC, TRANSPARENT);
    const COLORREF text = chosen ? colours.selected_text : colours.text;
    const COLORREF muted = chosen ? colours.selected_text : colours.muted;
    const int pad = scaled(k_padding);

    // The columns from the right; only what was sent itself has a time and a result.
    RECT result = item.rcItem;
    result.right -= pad;
    result.left = result.right - scaled(k_result_width);
    RECT time = result;
    time.right = result.left - pad;
    time.left = time.right - scaled(k_time_width);
    RECT size = time;
    size.right = time.left - pad;
    size.left = size.right - scaled(k_size_width);
    SetTextColor(item.hDC, muted);
    draw_text(item.hDC, size_of(shown.row), size, DT_RIGHT);
    if (shown.depth == 0) {
        draw_text(item.hDC, time_of(shown.row.time), time, DT_RIGHT);
        draw_text(item.hDC, result_of(shown.row.state), result, DT_LEFT);
    }

    RECT arrow = item.rcItem;
    arrow.left += pad + (shown.depth * scaled(k_arrow_width));
    arrow.right = arrow.left + scaled(k_arrow_width);
    if (shown.row.folder) {
        // A small triangle: pointing down when open, to the right when closed.
        draw_text(item.hDC, shown.open ? L"\u25BE" : L"\u25B8", arrow, DT_CENTER);
    }
    RECT name = item.rcItem;
    name.left = arrow.right + (pad / 2);
    name.right = size.left - pad;
    SetTextColor(item.hDC, text);
    draw_text(item.hDC, shown.row.name, name, DT_END_ELLIPSIS);
}

void LogList::clicked(POINT at) const {
    const LRESULT hit = SendMessageW(m_list, LB_ITEMFROMPOINT, 0, MAKELPARAM(at.x, at.y));
    const auto index = static_cast<std::size_t>(LOWORD(hit));
    if (HIWORD(hit) == 0 && index < m_tree->shown().size()) {
        m_toggle(index); // anywhere on a folder's row, not only on its arrow
    }
}

LRESULT CALLBACK LogList::procedure(
    HWND list, UINT message, WPARAM wparam, LPARAM lparam, UINT_PTR id, DWORD_PTR self
) {
    if (message == WM_NCDESTROY) {
        RemoveWindowSubclass(list, &LogList::procedure, id);
    } else if (message == WM_LBUTTONDOWN || message == WM_LBUTTONDBLCLK) {
        const LRESULT handled = DefSubclassProc(list, message, wparam, lparam);
        const auto* const owner = std::bit_cast<const LogList*>(self);
        owner->clicked({.x = GET_X_LPARAM(lparam), .y = GET_Y_LPARAM(lparam)});
        return handled;
    }
    return DefSubclassProc(list, message, wparam, lparam);
}

} // namespace viewport::host::drop

// Edit and combo boxes in the dark theme: Windows has no documented dark look for them, so a
// subclass paints an edit box's border and the whole of a combo box.

#include <windows.h>

#include <commctrl.h>
#include <uxtheme.h>

#include <wil/resource.h>

#include <array>
#include <bit>
#include <optional>
#include <string>
#include <utility>

#include "ui/theme.hpp"
#include "ui/theme_palette.hpp"

namespace viewport::ui::theme {

namespace {

constexpr UINT_PTR k_subclass = 1;

[[nodiscard]] COLORREF edge_colour(HWND control, bool focused) noexcept {
    if (IsWindowEnabled(control) == FALSE) {
        return k_border_disabled;
    }
    return focused ? k_accent : k_border;
}

/// Replaces the sunken border: a one-pixel outline, and the field colour over the rest of it.
void paint_edit_border(HWND edit) noexcept {
    const auto device = wil::GetWindowDC(edit);
    RECT window{};
    POINT client{};
    GetWindowRect(edit, &window);
    ClientToScreen(edit, &client);
    // How far the client area sits inside the window: the width of the border Windows drew.
    const auto width = static_cast<int>(client.x - window.left);
    RECT ring{
        .left = 0,
        .top = 0,
        .right = window.right - window.left,
        .bottom = window.bottom - window.top,
    };
    frame(device.get(), ring, edge_colour(edit, GetFocus() == edit));
    for (int inset = 1; inset < width; ++inset) {
        InflateRect(&ring, -1, -1);
        frame(device.get(), ring, k_field);
    }
}
/// The down arrow of a combo box, centred in `area`.
void paint_arrow(HDC device, const RECT& area, COLORREF colour) noexcept {
    const int reach = (area.right - area.left) / 5;
    const int x = (area.left + area.right) / 2;
    const int y = (area.top + area.bottom) / 2;
    const std::array points{
        POINT{.x = x - reach, .y = y - (reach / 2)},
        POINT{.x = x, .y = y + (reach / 2)},
        POINT{.x = x + reach + 1, .y = y - (reach / 2) - 1},
    };
    SetDCPenColor(device, colour);
    const auto pen = wil::SelectObject(device, GetStockObject(DC_PEN));
    Polyline(device, points.data(), static_cast<int>(points.size()));
}

/// The chosen entry of a drop-down list (an editable combo box shows it in its edit field).
void paint_choice(HWND combo, HDC device, RECT area) noexcept {
    const LRESULT index = SendMessageW(combo, CB_GETCURSEL, 0, 0);
    std::array<wchar_t, 128> text{};
    const LRESULT length = SendMessageW(combo, CB_GETLBTEXTLEN, static_cast<WPARAM>(index), 0);
    if (index < 0 || length < 0 || std::cmp_greater_equal(length, text.size())) {
        return;
    }
    SendMessageW(
        combo, CB_GETLBTEXT, static_cast<WPARAM>(index), std::bit_cast<LPARAM>(text.data())
    );
    auto* const font = std::bit_cast<HFONT>(SendMessageW(combo, WM_GETFONT, 0, 0));
    const auto selected = wil::SelectObject(device, font);
    SetBkMode(device, TRANSPARENT);
    SetTextColor(device, IsWindowEnabled(combo) != FALSE ? k_text : k_text_disabled);
    area.left += GetSystemMetricsForDpi(SM_CXEDGE, GetDpiForWindow(combo)) * 2;
    DrawTextW(
        device,
        text.data(),
        static_cast<int>(length),
        &area,
        DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS
    );
}

void paint_combo(HWND combo) noexcept {
    const auto paint = wil::BeginPaint(combo);
    HDC device = paint.get();
    COMBOBOXINFO info{.cbSize = sizeof(info)};
    GetComboBoxInfo(combo, &info);
    RECT client{};
    GetClientRect(combo, &client);
    constexpr DWORD k_kind_mask = 3; // CBS_SIMPLE, CBS_DROPDOWN and CBS_DROPDOWNLIST
    const bool editable = (static_cast<DWORD>(GetWindowLongPtrW(combo, GWL_STYLE)) & k_kind_mask)
                          == DWORD{CBS_DROPDOWN};
    if (editable) {
        const RECT& field = info.rcItem;
        ExcludeClipRect(device, field.left, field.top, field.right, field.bottom);
    }
    const auto* const focus = GetFocus();
    const bool focused = focus == combo || (editable && focus == info.hwndItem);
    fill(device, client, k_field);
    frame(device, client, edge_colour(combo, focused));
    RECT arrow = client;
    arrow.left = arrow.right - GetSystemMetricsForDpi(SM_CXVSCROLL, GetDpiForWindow(combo));
    paint_arrow(device, arrow, IsWindowEnabled(combo) != FALSE ? k_text : k_text_disabled);
    if (!editable) {
        RECT text = client;
        text.right = arrow.left;
        paint_choice(combo, device, text);
    }
}

/// Colours of a combo box's own edit field and drop-down list.
[[nodiscard]] LRESULT combo_part_colours(HWND combo, HDC device) noexcept {
    SetTextColor(device, IsWindowEnabled(combo) != FALSE ? k_text : k_text_disabled);
    SetBkColor(device, k_field);
    SetDCBrushColor(device, k_field);
    return std::bit_cast<LRESULT>(GetStockObject(DC_BRUSH));
}

/// Messages after which Windows may have drawn over the dark painting, or it has to change.
[[nodiscard]] bool needs_repaint(UINT message) noexcept {
    switch (message) {
        case WM_SETFOCUS:
        case WM_KILLFOCUS:
        case WM_ENABLE:
        case WM_LBUTTONDOWN:
        case WM_LBUTTONUP:
        case WM_KEYDOWN:
        case WM_MOUSEWHEEL:
        case WM_COMMAND:
        case CB_SETCURSEL:
            return true;
        default:
            return false;
    }
}

LRESULT CALLBACK field_procedure(
    HWND control, UINT message, WPARAM wparam, LPARAM lparam, UINT_PTR id, DWORD_PTR is_combo
) noexcept {
    if (message == WM_NCDESTROY) {
        RemoveWindowSubclass(control, &field_procedure, id);
        return DefSubclassProc(control, message, wparam, lparam);
    }
    if (!dark()) {
        return DefSubclassProc(control, message, wparam, lparam);
    }
    if (is_combo != 0) {
        if (message == WM_PAINT) {
            paint_combo(control);
            return 0;
        }
        if (message == WM_CTLCOLOREDIT || message == WM_CTLCOLORLISTBOX
            || message == WM_CTLCOLORSTATIC) {
            return combo_part_colours(control, std::bit_cast<HDC>(wparam));
        }
    }
    const LRESULT result = DefSubclassProc(control, message, wparam, lparam);
    if (is_combo != 0) {
        if (needs_repaint(message)) {
            InvalidateRect(control, nullptr, FALSE);
        }
    } else if (message == WM_NCPAINT) {
        paint_edit_border(control);
    } else if (needs_repaint(message)) {
        RedrawWindow(control, nullptr, nullptr, RDW_FRAME | RDW_INVALIDATE);
    }
    return result;
}

} // namespace

void attach_field(HWND control) noexcept {
    std::array<wchar_t, 32> name{};
    GetClassNameW(control, name.data(), static_cast<int>(name.size()));
    const bool combo = lstrcmpiW(name.data(), WC_COMBOBOXW) == 0;
    // The themed look would paint over the dark one (hover fades); empty names turn it off and
    // null restores it.
    const wchar_t* const names = dark() ? L"" : nullptr;
    SetWindowTheme(control, names, names);
    SetWindowSubclass(control, &field_procedure, k_subclass, combo ? 1 : 0);
}

} // namespace viewport::ui::theme

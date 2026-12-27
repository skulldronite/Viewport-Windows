// Custom drawing of buttons, checkboxes and sliders in the dark theme.

#include <windows.h>

#include <commctrl.h>

#include <wil/resource.h>

#include <array>
#include <bit>

#include "ui/theme_palette.hpp"

namespace viewport::ui::theme {

namespace {

// Sizes in device-independent pixels.
constexpr int k_box_size = 14;
constexpr int k_box_gap = 6;
constexpr int k_tick_length = 4;
constexpr int k_corner = 4;

[[nodiscard]] int scaled(HWND control, int dips) noexcept {
    return MulDiv(dips, static_cast<int>(GetDpiForWindow(control)), USER_DEFAULT_SCREEN_DPI);
}

[[nodiscard]] bool keyboard_focus(HWND control) noexcept {
    return GetFocus() == control
           && (static_cast<DWORD>(SendMessageW(control, WM_QUERYUISTATE, 0, 0))
               & DWORD{UISF_HIDEFOCUS})
                  == 0;
}

void draw_caption(HWND control, HDC device, RECT area, UINT format) noexcept {
    std::array<wchar_t, 128> text{};
    const int length = GetWindowTextW(control, text.data(), static_cast<int>(text.size()));
    auto* const font = std::bit_cast<HFONT>(SendMessageW(control, WM_GETFONT, 0, 0));
    const auto selected = wil::SelectObject(device, font);
    SetBkMode(device, TRANSPARENT);
    SetTextColor(device, IsWindowEnabled(control) != FALSE ? k_text : k_text_disabled);
    DrawTextW(device, text.data(), length, &area, format | DT_SINGLELINE | DT_VCENTER);
}

void draw_push_button(const NMCUSTOMDRAW& draw, bool is_default) noexcept {
    HWND control = draw.hdr.hwndFrom;
    HDC device = draw.hdc;
    const bool enabled = IsWindowEnabled(control) != FALSE;
    COLORREF face = k_button;
    if ((draw.uItemState & CDIS_SELECTED) != 0) {
        face = k_button_pressed;
    } else if ((draw.uItemState & CDIS_HOT) != 0) {
        face = k_button_hot;
    }
    COLORREF edge = enabled ? k_border : k_border_disabled;
    if (enabled && (is_default || keyboard_focus(control))) {
        edge = k_accent;
    }
    const RECT area = draw.rc;
    fill(device, area, k_window);
    SetDCBrushColor(device, enabled ? face : k_window);
    SetDCPenColor(device, edge);
    const auto brush = wil::SelectObject(device, GetStockObject(DC_BRUSH));
    const auto pen = wil::SelectObject(device, GetStockObject(DC_PEN));
    const int corner = scaled(control, k_corner);
    RoundRect(device, area.left, area.top, area.right, area.bottom, corner, corner);
    draw_caption(control, device, area, DT_CENTER);
}

void draw_check_mark(HWND control, HDC device, const RECT& box, COLORREF colour) noexcept {
    const int width = box.right - box.left;
    const int height = box.bottom - box.top;
    // The mark's three points, in tenths of the box.
    const auto at = [&](int x_tenths, int y_tenths) {
        return POINT{
            .x = box.left + MulDiv(width, x_tenths, 10),
            .y = box.top + MulDiv(height, y_tenths, 10),
        };
    };
    const std::array points{at(2, 5), at(4, 7), at(8, 3)};
    const wil::unique_hpen thick{CreatePen(PS_SOLID, scaled(control, 2), colour)};
    const auto pen = wil::SelectObject(device, thick.get());
    Polyline(device, points.data(), static_cast<int>(points.size()));
}

void draw_checkbox(const NMCUSTOMDRAW& draw) noexcept {
    HWND control = draw.hdr.hwndFrom;
    HDC device = draw.hdc;
    const bool enabled = IsWindowEnabled(control) != FALSE;
    const bool checked = SendMessageW(control, BM_GETCHECK, 0, 0) == BST_CHECKED;
    fill(device, draw.rc, k_window);

    const int size = scaled(control, k_box_size);
    const int top = draw.rc.top + ((draw.rc.bottom - draw.rc.top - size) / 2);
    const RECT box{
        .left = draw.rc.left,
        .top = top,
        .right = draw.rc.left + size,
        .bottom = top + size,
    };
    fill(device, box, (draw.uItemState & CDIS_HOT) != 0 ? k_button_hot : k_field);
    frame(device, box, enabled ? k_border : k_border_disabled);
    if (checked) {
        draw_check_mark(control, device, box, enabled ? k_accent : k_text_disabled);
    }

    RECT text = draw.rc;
    text.left = box.right + scaled(control, k_box_gap);
    draw_caption(control, device, text, DT_LEFT);
    if (keyboard_focus(control)) {
        frame(device, draw.rc, k_accent);
    }
}

/// One mark under the slider for each step.
void draw_ticks(const NMCUSTOMDRAW& draw) noexcept {
    HWND slider = draw.hdr.hwndFrom;
    RECT channel{};
    RECT thumb{};
    RECT* const channel_out = &channel;
    RECT* const thumb_out = &thumb;
    SendMessageW(slider, TBM_GETCHANNELRECT, 0, std::bit_cast<LPARAM>(channel_out));
    SendMessageW(slider, TBM_GETTHUMBRECT, 0, std::bit_cast<LPARAM>(thumb_out));
    const int half = (thumb.right - thumb.left) / 2;
    const auto mark = [&](int x) {
        const int top = thumb.bottom + 1;
        const RECT tick{
            .left = x,
            .top = top,
            .right = x + 1,
            .bottom = top + scaled(slider, k_tick_length),
        };
        fill(draw.hdc, tick, k_border);
    };
    mark(channel.left + half);
    mark(channel.right - half - 1);
    // The positions between the two ends.
    const LRESULT count = SendMessageW(slider, TBM_GETNUMTICS, 0, 0) - 2;
    for (LRESULT index = 0; index < count; ++index) {
        mark(static_cast<int>(SendMessageW(slider, TBM_GETTICPOS, static_cast<WPARAM>(index), 0)));
    }
}

[[nodiscard]] LRESULT draw_slider(const NMCUSTOMDRAW& draw) noexcept {
    if (draw.dwDrawStage == CDDS_PREPAINT) {
        return CDRF_NOTIFYITEMDRAW;
    }
    if (draw.dwDrawStage != CDDS_ITEMPREPAINT) {
        return CDRF_DODEFAULT;
    }
    const bool enabled = IsWindowEnabled(draw.hdr.hwndFrom) != FALSE;
    if (draw.dwItemSpec == TBCD_CHANNEL) {
        fill(draw.hdc, draw.rc, enabled ? k_border : k_border_disabled);
    } else if (draw.dwItemSpec == TBCD_THUMB) {
        fill(draw.hdc, draw.rc, enabled ? k_accent : k_text_disabled);
    } else if (draw.dwItemSpec == TBCD_TICS) {
        draw_ticks(draw);
    }
    return CDRF_SKIPDEFAULT;
}

} // namespace

LRESULT draw_control(const NMCUSTOMDRAW& draw) noexcept {
    std::array<wchar_t, 32> name{};
    GetClassNameW(draw.hdr.hwndFrom, name.data(), static_cast<int>(name.size()));
    if (lstrcmpiW(name.data(), TRACKBAR_CLASSW) == 0) {
        return draw_slider(draw);
    }
    if (lstrcmpiW(name.data(), WC_BUTTONW) != 0 || draw.dwDrawStage != CDDS_PREPAINT) {
        return CDRF_DODEFAULT;
    }
    const auto type =
        static_cast<DWORD>(GetWindowLongPtrW(draw.hdr.hwndFrom, GWL_STYLE)) & DWORD{BS_TYPEMASK};
    if (type == BS_AUTOCHECKBOX || type == BS_CHECKBOX) {
        draw_checkbox(draw);
    } else {
        draw_push_button(draw, type == BS_DEFPUSHBUTTON);
    }
    return CDRF_SKIPDEFAULT;
}

} // namespace viewport::ui::theme

#include "client/ui/overlay_button.hpp"

#include <windows.h>

#include <wil/resource.h>

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "common/error.hpp"
#include "ui/controls.hpp"
#include "ui/window.hpp"

namespace viewport::client {

namespace {

// Height in DIPs and text size in points.
constexpr int k_height = 22;
constexpr int k_text_points = 8;
/// Faint enough to see the host's title bar through it.
constexpr BYTE k_opacity = 170;
constexpr COLORREF k_background = RGB(32, 32, 32);
constexpr COLORREF k_text = RGB(255, 255, 255);

} // namespace

Result<std::unique_ptr<OverlayButton>>
OverlayButton::create(HWND owner, Look look, std::function<void()> clicked) {
    // Private constructor, so std::make_unique cannot be used.
    std::unique_ptr<OverlayButton> button{
        new OverlayButton{owner, std::move(look), std::move(clicked)}
    };
    const Creation creation{
        .class_name = L"Viewport.OverlayButton",
        .title = button->m_look.label,
        .style = WS_POPUP,
        .ex_style = WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_LAYERED,
        .width_dips = button->m_look.width_dips,
        .height_dips = k_height,
        .owner = owner,
    };
    if (auto created = button->create_window(creation); !created) {
        return std::unexpected{std::move(created.error())};
    }
    if (SetLayeredWindowAttributes(button->handle(), 0, k_opacity, LWA_ALPHA) == FALSE) {
        return std::unexpected{last_win32_error("SetLayeredWindowAttributes")};
    }
    return button;
}

void OverlayButton::show() {
    follow_owner();
    ShowWindow(handle(), SW_SHOWNOACTIVATE);
}

void OverlayButton::follow_owner() {
    RECT client{};
    if (GetClientRect(m_owner, &client) == FALSE) {
        return;
    }
    POINT top_left{.x = client.left, .y = client.top};
    ClientToScreen(m_owner, &top_left);
    const UINT dpi = GetDpiForWindow(m_owner);
    m_font = ui::create_font(dpi, k_text_points);
    const int middle = top_left.x + ((client.right - client.left) / 2);
    SetWindowPos(
        handle(),
        nullptr,
        middle + ui::scale(m_look.left_dips, dpi),
        top_left.y,
        ui::scale(m_look.width_dips, dpi),
        ui::scale(k_height, dpi),
        SWP_NOZORDER | SWP_NOACTIVATE
    );
    InvalidateRect(handle(), nullptr, FALSE);
}

std::optional<LRESULT>
OverlayButton::on_message(UINT message, WPARAM /*wparam*/, LPARAM /*lparam*/) {
    switch (message) {
        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;
        case WM_SETCURSOR:
            SetCursor(LoadCursorW(nullptr, IDC_HAND));
            return TRUE;
        case WM_LBUTTONUP:
            if (m_clicked) {
                m_clicked();
            }
            return 0;
        case WM_ERASEBKGND:
            return 1; // WM_PAINT covers everything
        case WM_PAINT:
            paint();
            return 0;
        default:
            return std::nullopt;
    }
}

void OverlayButton::paint() {
    PAINTSTRUCT paint_info{};
    HDC device = BeginPaint(handle(), &paint_info);
    RECT area{};
    GetClientRect(handle(), &area);
    const wil::unique_hbrush background{CreateSolidBrush(k_background)};
    FillRect(device, &area, background.get());
    auto* const previous = SelectObject(device, m_font.get());
    SetBkMode(device, TRANSPARENT);
    SetTextColor(device, k_text);
    DrawTextW(
        device,
        m_look.label.c_str(),
        static_cast<int>(m_look.label.size()),
        &area,
        DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX
    );
    SelectObject(device, previous);
    EndPaint(handle(), &paint_info);
}

} // namespace viewport::client

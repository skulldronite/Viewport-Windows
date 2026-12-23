#include "client/ui/attention_button.hpp"

#include <windows.h>

#include <wil/resource.h>

#include <functional>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>

#include "common/error.hpp"
#include "ui/controls.hpp"
#include "ui/window.hpp"

namespace viewport::client {

namespace {

// Size in DIPs and text size in points.
constexpr int k_width = 96;
constexpr int k_height = 22;
constexpr int k_text_points = 8;
/// Faint enough to see the host's title bar through it.
constexpr BYTE k_opacity = 170;
constexpr COLORREF k_background = RGB(32, 32, 32);
constexpr COLORREF k_text = RGB(255, 255, 255);
constexpr std::wstring_view k_label = L"Ctrl+Alt+Del";

} // namespace

Result<std::unique_ptr<AttentionButton>>
AttentionButton::create(HWND owner, std::function<void()> clicked) {
    // Private constructor, so std::make_unique cannot be used.
    std::unique_ptr<AttentionButton> button{new AttentionButton{owner, std::move(clicked)}};
    const Creation creation{
        .class_name = L"Viewport.AttentionButton",
        .title = k_label,
        .style = WS_POPUP,
        .ex_style = WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_LAYERED,
        .width_dips = k_width,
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

void AttentionButton::show() {
    follow_owner();
    ShowWindow(handle(), SW_SHOWNOACTIVATE);
}

void AttentionButton::follow_owner() {
    RECT client{};
    if (GetClientRect(m_owner, &client) == FALSE) {
        return;
    }
    POINT top_left{.x = client.left, .y = client.top};
    ClientToScreen(m_owner, &top_left);
    const UINT dpi = GetDpiForWindow(m_owner);
    m_font = ui::create_font(dpi, k_text_points);
    const int width = ui::scale(k_width, dpi);
    SetWindowPos(
        handle(),
        nullptr,
        top_left.x + (((client.right - client.left) - width) / 2),
        top_left.y,
        width,
        ui::scale(k_height, dpi),
        SWP_NOZORDER | SWP_NOACTIVATE
    );
    InvalidateRect(handle(), nullptr, FALSE);
}

std::optional<LRESULT>
AttentionButton::on_message(UINT message, WPARAM /*wparam*/, LPARAM /*lparam*/) {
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

void AttentionButton::paint() {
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
        k_label.data(),
        static_cast<int>(k_label.size()),
        &area,
        DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX
    );
    SelectObject(device, previous);
    EndPaint(handle(), &paint_info);
}

} // namespace viewport::client

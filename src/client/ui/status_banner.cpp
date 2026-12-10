#include "client/ui/status_banner.hpp"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <format>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "common/error.hpp"
#include "common/text.hpp"
#include "ui/controls.hpp"
#include "ui/window.hpp"

namespace viewport::client {

namespace {

constexpr UINT_PTR k_tick_timer = 1;
constexpr UINT k_tick_ms = 1000;
// Size and placement in DIPs, and the text size in points.
constexpr int k_width = 380;
constexpr int k_height = 34;
constexpr int k_top_margin = 16;
constexpr int k_text_points = 10;
constexpr COLORREF k_background = RGB(32, 32, 32);
constexpr COLORREF k_text = RGB(255, 255, 255);

[[nodiscard]] std::string countdown(std::chrono::steady_clock::duration left) {
    const auto seconds =
        std::max<long long>(std::chrono::ceil<std::chrono::seconds>(left).count(), 0);
    constexpr long long k_seconds_per_minute = 60;
    return std::format(
        "Connection lost - reconnecting ({}:{:02} left)",
        seconds / k_seconds_per_minute,
        seconds % k_seconds_per_minute
    );
}

} // namespace

Result<std::unique_ptr<StatusBanner>> StatusBanner::create(HWND owner) {
    // Private constructor, so std::make_unique cannot be used.
    std::unique_ptr<StatusBanner> banner{new StatusBanner{owner}};
    const Creation creation{
        .class_name = L"Viewport.StatusBanner",
        .title = L"",
        .style = WS_POPUP,
        .ex_style = WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        .width_dips = k_width,
        .height_dips = k_height,
        .owner = owner,
    };
    if (auto created = banner->create_window(creation); !created) {
        return std::unexpected{std::move(created.error())};
    }
    return banner;
}

void StatusBanner::show_until(Clock::time_point deadline) {
    m_deadline = deadline;
    follow_owner();
    SetTimer(handle(), k_tick_timer, k_tick_ms, nullptr);
    InvalidateRect(handle(), nullptr, FALSE);
    ShowWindow(handle(), SW_SHOWNOACTIVATE);
}

void StatusBanner::hide() {
    m_deadline.reset();
    KillTimer(handle(), k_tick_timer);
    ShowWindow(handle(), SW_HIDE);
}

void StatusBanner::follow_owner() {
    RECT client{};
    if (GetClientRect(m_owner, &client) == FALSE) {
        return;
    }
    POINT top_left{.x = client.left, .y = client.top};
    ClientToScreen(m_owner, &top_left);
    const UINT dpi = GetDpiForWindow(m_owner);
    const int width = ui::scale(k_width, dpi);
    const int height = ui::scale(k_height, dpi);
    const int x = top_left.x + (((client.right - client.left) - width) / 2);
    const int y = top_left.y + ui::scale(k_top_margin, dpi);
    SetWindowPos(handle(), nullptr, x, y, width, height, SWP_NOZORDER | SWP_NOACTIVATE);
    m_font = ui::create_font(dpi, k_text_points);
}

std::optional<LRESULT> StatusBanner::on_message(UINT message, WPARAM wparam, LPARAM /*lparam*/) {
    switch (message) {
        case WM_TIMER:
            if (wparam == k_tick_timer) {
                InvalidateRect(handle(), nullptr, FALSE);
                return 0;
            }
            return std::nullopt;
        case WM_NCHITTEST:
            return HTTRANSPARENT; // clicks go to the stream window underneath
        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;
        case WM_ERASEBKGND:
            return 1; // WM_PAINT covers everything
        case WM_PAINT:
            paint();
            return 0;
        default:
            return std::nullopt;
    }
}

void StatusBanner::paint() {
    PAINTSTRUCT paint_info{};
    HDC device = BeginPaint(handle(), &paint_info);
    RECT area{};
    GetClientRect(handle(), &area);
    const wil::unique_hbrush background{CreateSolidBrush(k_background)};
    FillRect(device, &area, background.get());

    const auto left = m_deadline ? *m_deadline - Clock::now() : Clock::duration{};
    const auto text = to_wide(countdown(left)).value_or(std::wstring{});
    auto* const previous = SelectObject(device, m_font.get());
    SetBkMode(device, TRANSPARENT);
    SetTextColor(device, k_text);
    DrawTextW(
        device,
        text.c_str(),
        static_cast<int>(text.size()),
        &area,
        DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX
    );
    SelectObject(device, previous);
    EndPaint(handle(), &paint_info);
}

} // namespace viewport::client

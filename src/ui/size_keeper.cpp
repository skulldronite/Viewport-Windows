#include "ui/size_keeper.hpp"

#include <windows.h>

#include <algorithm>
#include <bit>
#include <optional>

namespace viewport::ui {

namespace {

constexpr UINT_PTR k_settle_timer = 0x5653;
/// Long enough for a resolution and scale change to have finished.
constexpr UINT k_settle_milliseconds = 700;

[[nodiscard]] int to_pixels(LONG dips, UINT dpi) noexcept {
    return MulDiv(static_cast<int>(dips), static_cast<int>(dpi), USER_DEFAULT_SCREEN_DPI);
}

/// The whole window's size for a client area of `dips` at `dpi`.
[[nodiscard]] SIZE window_size(HWND window, SIZE dips, UINT dpi) noexcept {
    RECT frame{
        .left = 0,
        .top = 0,
        .right = to_pixels(dips.cx, dpi),
        .bottom = to_pixels(dips.cy, dpi),
    };
    AdjustWindowRectExForDpi(
        &frame,
        static_cast<DWORD>(GetWindowLongPtrW(window, GWL_STYLE)),
        FALSE,
        static_cast<DWORD>(GetWindowLongPtrW(window, GWL_EXSTYLE)),
        dpi
    );
    return {.cx = frame.right - frame.left, .cy = frame.bottom - frame.top};
}

[[nodiscard]] SIZE size_of(HWND window) noexcept {
    RECT area{};
    GetWindowRect(window, &area);
    return {.cx = area.right - area.left, .cy = area.bottom - area.top};
}

void settle_soon(HWND window) noexcept {
    SetTimer(window, k_settle_timer, k_settle_milliseconds, nullptr);
}

} // namespace

void SizeKeeper::start(SIZE client_dips, bool resizable) noexcept {
    m_dips = client_dips;
    m_minimum_dips = client_dips;
    m_resizable = resizable;
}

void SizeKeeper::place(HWND window, UINT dpi, std::optional<POINT> position) noexcept {
    m_placed_dpi = dpi;
    if (IsZoomed(window) != FALSE) {
        return; // Windows sizes a maximised window
    }
    SIZE size = window_size(window, m_dips, dpi);
    if (IsIconic(window) != FALSE) { // the size it will be restored to
        WINDOWPLACEMENT placement{};
        placement.length = sizeof(placement);
        if (GetWindowPlacement(window, &placement) != FALSE) {
            RECT& normal = placement.rcNormalPosition;
            normal.right = normal.left + size.cx;
            normal.bottom = normal.top + size.cy;
            SetWindowPlacement(window, &placement);
        }
        return;
    }
    RECT now{};
    GetWindowRect(window, &now);
    POINT to = position.value_or(POINT{.x = now.left, .y = now.top});
    MONITORINFO monitor{};
    monitor.cbSize = sizeof(monitor);
    if (GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &monitor) != FALSE) {
        const RECT& work = monitor.rcWork;
        size.cx = std::min(size.cx, work.right - work.left);
        size.cy = std::min(size.cy, work.bottom - work.top);
        to.x = std::clamp(to.x, work.left, work.right - size.cx);
        to.y = std::clamp(to.y, work.top, work.bottom - size.cy);
    }
    SetWindowPos(window, nullptr, to.x, to.y, size.cx, size.cy, SWP_NOZORDER | SWP_NOACTIVATE);
}

void SizeKeeper::remember(HWND window) noexcept {
    const SIZE now = size_of(window);
    if ((now.cx == m_size_before_move.cx && now.cy == m_size_before_move.cy)
        || IsZoomed(window) != FALSE) {
        return; // only moved
    }
    RECT client{};
    GetClientRect(window, &client);
    const int dpi = static_cast<int>(GetDpiForWindow(window));
    m_dips = {
        .cx = MulDiv(client.right, USER_DEFAULT_SCREEN_DPI, dpi),
        .cy = MulDiv(client.bottom, USER_DEFAULT_SCREEN_DPI, dpi),
    };
}

SizeKeeper::Outcome
SizeKeeper::follow(HWND window, UINT message, WPARAM wparam, LPARAM lparam) noexcept {
    switch (message) {
        case WM_DPICHANGED: {
            const RECT& suggested = *std::bit_cast<const RECT*>(lparam);
            place(window, HIWORD(wparam), POINT{.x = suggested.left, .y = suggested.top});
            settle_soon(window);
            return {.handled = true, .rescaled = true};
        }
        case WM_DISPLAYCHANGE:
            m_screen_changed = true;
            settle_soon(window);
            return {};
        case WM_SETTINGCHANGE:
            settle_soon(window);
            return {};
        case WM_TIMER: {
            if (wparam != k_settle_timer) {
                return {};
            }
            KillTimer(window, k_settle_timer);
            const UINT dpi = GetDpiForWindow(window);
            const bool rescaled = dpi != m_placed_dpi;
            if (rescaled || m_screen_changed) {
                m_screen_changed = false;
                place(window, dpi);
            }
            return {.handled = true, .rescaled = rescaled};
        }
        case WM_SIZE:
            if (wparam == SIZE_MINIMIZED) {
                m_minimized = true;
            } else if (m_minimized) {
                m_minimized = false;
                settle_soon(window); // the scaling may have changed meanwhile
            }
            return {};
        case WM_ENTERSIZEMOVE:
            m_size_before_move = size_of(window);
            return {};
        case WM_EXITSIZEMOVE:
            remember(window);
            return {};
        case WM_GETMINMAXINFO:
            if (m_resizable) {
                const SIZE least = window_size(window, m_minimum_dips, GetDpiForWindow(window));
                auto& limits = *std::bit_cast<MINMAXINFO*>(lparam);
                limits.ptMinTrackSize = {.x = least.cx, .y = least.cy};
                return {.handled = true};
            }
            return {};
        default:
            return {};
    }
}

} // namespace viewport::ui

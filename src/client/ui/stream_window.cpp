#include "client/ui/stream_window.hpp"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>

#include "client/ui/cursor_image.hpp"
#include "client/ui/cursor_scale.hpp"
#include "client/ui/keyboard_hook.hpp"
#include "client/ui/overlay_button.hpp"
#include "client/ui/status_banner.hpp"
#include "common/error.hpp"
#include "common/log.hpp"
#include "common/text.hpp"
#include "ui/theme.hpp"
#include "ui/window.hpp"

namespace viewport::client {

namespace {

/// The buttons over the picture, in DIPs.
constexpr int k_attention_width = 96;
constexpr int k_lock_width = 48;
constexpr int k_button_gap = 4;

constexpr DWORD k_style = WS_OVERLAPPEDWINDOW;
/// Posted to toggle full screen: never toggled from inside the keyboard hook's callback.
constexpr UINT k_toggle_full_screen = WM_APP + 1;
/// Smallest client area, in DIPs; below this the picture is too small to be of use.
constexpr int k_min_width = 320;
constexpr int k_min_height = 180;

/// The frame's size around a client area, in physical pixels at `dpi`.
[[nodiscard]] SIZE frame_overhead(UINT dpi) noexcept {
    RECT frame{.left = 0, .top = 0, .right = 0, .bottom = 0};
    AdjustWindowRectExForDpi(&frame, k_style, FALSE, 0, dpi);
    return SIZE{.cx = frame.right - frame.left, .cy = frame.bottom - frame.top};
}

} // namespace

Result<std::unique_ptr<StreamWindow>>
StreamWindow::create(std::string_view title, int stream_width, int stream_height) {
    if (stream_width <= 0 || stream_height <= 0) {
        return make_unexpected(ErrorKind::InvalidArgument, "the stream has no size");
    }
    auto wide_title = to_wide(title);
    if (!wide_title) {
        return std::unexpected{std::move(wide_title.error())};
    }
    // Private constructor, so std::make_unique cannot be used.
    std::unique_ptr<StreamWindow> window{new StreamWindow{stream_width, stream_height}};
    const Creation creation{
        .class_name = L"Viewport.StreamWindow",
        .title = *wide_title,
        .style = k_style,
        .ex_style = 0,
        .width_dips = CW_USEDEFAULT,
        .height_dips = CW_USEDEFAULT,
    };
    if (auto created = window->create_window(creation); !created) {
        return std::unexpected{std::move(created.error())};
    }
    ui::theme::apply_title_bar(window->handle());
    if (auto accepting = window->m_drop_target.accept(
            window->handle(),
            [target = window.get()](std::vector<std::filesystem::path> files, POINT screen) {
                target->on_dropped(std::move(files), screen);
            }
        );
        !accepting) {
        log::warning("files cannot be dropped here: {}", accepting.error().describe());
    }
    window->fit_to_work_area(stream_width, stream_height);
    if (auto banner = StatusBanner::create(window->handle())) {
        window->m_banner = std::move(*banner);
    } else {
        log::warning("no status banner: {}", banner.error().describe());
    }
    // Ctrl+Alt+Del stays in the middle, with Lock right of it.
    window->add_button(
        {
            .label = L"Ctrl+Alt+Del",
            .width_dips = k_attention_width,
            .left_dips = -k_attention_width / 2,
        },
        &Events::secure_attention
    );
    window->add_button(
        {
            .label = L"Lock",
            .width_dips = k_lock_width,
            .left_dips = (k_attention_width / 2) + k_button_gap,
        },
        &Events::lock
    );
    return window;
}

void StreamWindow::set_stream_size(int stream_width, int stream_height) noexcept {
    m_input.set_picture_size(stream_width, stream_height);
}

void StreamWindow::show_reconnecting(std::chrono::steady_clock::time_point deadline) {
    if (m_banner) {
        m_banner->show_until(deadline);
    }
}

void StreamWindow::hide_reconnecting() {
    if (m_banner) {
        m_banner->hide();
    }
}

void StreamWindow::show_message(std::string_view message) {
    if (m_banner) {
        m_banner->show_message(message);
    }
}

StreamWindow::StreamWindow(int stream_width, int stream_height)
    : m_input{stream_width, stream_height} {}

void StreamWindow::set_events(Events events) {
    m_events = std::move(events);
    m_input.set_events(
        InputCapture::Events{
            .send = m_events.input,
            .toggle_full_screen = [this] { PostMessageW(handle(), k_toggle_full_screen, 0, 0); },
        }
    );
}

void StreamWindow::set_cursor(const protocol::CursorShape& shape) {
    m_cursor_shape = shape;
    apply_cursor_shape();
}

void StreamWindow::apply_cursor_shape() {
    if (!m_cursor_shape) {
        return;
    }
    // Drawn for this window's scaling, so a 200 % host's pointer is not twice the usual size.
    auto cursor = create_cursor(scale_cursor(*m_cursor_shape, GetDpiForWindow(handle())));
    if (!cursor) {
        log::warning("host cursor not shown: {}", cursor.error().describe());
        return;
    }
    m_cursor = std::move(*cursor);
    refresh_cursor();
}

void StreamWindow::set_cursor_visible(bool visible) {
    m_cursor_visible = visible;
    refresh_cursor();
}

HCURSOR StreamWindow::current_cursor() const noexcept {
    if (!m_cursor_visible) {
        return nullptr;
    }
    return m_cursor ? m_cursor.get() : LoadCursorW(nullptr, IDC_ARROW);
}

void StreamWindow::refresh_cursor() const noexcept {
    POINT point{};
    if (GetCursorPos(&point) == FALSE || WindowFromPoint(point) != handle()) {
        return;
    }
    RECT client{};
    GetClientRect(handle(), &client);
    if (ScreenToClient(handle(), &point) != FALSE && PtInRect(&client, point) != FALSE) {
        SetCursor(current_cursor());
    }
}

void StreamWindow::toggle_full_screen() {
    m_input.release_all(); // the window changes shape under any drag in progress
    if (m_full_screen) {
        m_hook.reset();
        SetWindowLongPtrW(
            handle(), GWL_STYLE, static_cast<LONG_PTR>(k_style | static_cast<DWORD>(WS_VISIBLE))
        );
        SetWindowPlacement(handle(), &m_windowed_placement);
        SetWindowPos(
            handle(),
            nullptr,
            0,
            0,
            0,
            0,
            SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED
        );
        m_full_screen = false;
        return;
    }
    MONITORINFO monitor{};
    monitor.cbSize = sizeof(monitor);
    m_windowed_placement.length = sizeof(m_windowed_placement);
    if (GetWindowPlacement(handle(), &m_windowed_placement) == FALSE
        || GetMonitorInfoW(MonitorFromWindow(handle(), MONITOR_DEFAULTTONEAREST), &monitor)
               == FALSE) {
        return;
    }
    const RECT& screen = monitor.rcMonitor;
    SetWindowLongPtrW(
        handle(),
        GWL_STYLE,
        static_cast<LONG_PTR>(static_cast<DWORD>(WS_POPUP) | static_cast<DWORD>(WS_VISIBLE))
    );
    SetWindowPos(
        handle(),
        HWND_TOP,
        screen.left,
        screen.top,
        screen.right - screen.left,
        screen.bottom - screen.top,
        SWP_NOOWNERZORDER | SWP_FRAMECHANGED
    );
    m_full_screen = true;

    // Win, Alt+Tab and the like now go to the host, but only while this window is in front.
    // Every key event is shown to InputCapture, even when another window is in front, so it can
    // let Windows see the release of any key Windows saw pressed.
    auto hook = KeyboardHook::install([this](const KBDLLHOOKSTRUCT& key) {
        return m_input.on_hook_key(key, GetForegroundWindow() == handle());
    });
    if (hook) {
        m_hook = std::move(*hook);
    } else {
        log::warning("full screen without the keyboard hook: {}", hook.error().describe());
    }
}

void StreamWindow::show() {
    ShowWindow(handle(), SW_SHOW);
    SetForegroundWindow(handle());
    for (const auto& button : m_buttons) {
        button->show();
    }
}

void StreamWindow::fit_to_work_area(int stream_width, int stream_height) const {
    MONITORINFO monitor{};
    monitor.cbSize = sizeof(monitor);
    if (GetMonitorInfoW(MonitorFromWindow(handle(), MONITOR_DEFAULTTOPRIMARY), &monitor) == FALSE) {
        return;
    }
    const RECT& work = monitor.rcWork;
    const SIZE overhead = frame_overhead(dpi());
    const int available_width = (work.right - work.left) - overhead.cx;
    const int available_height = (work.bottom - work.top) - overhead.cy;
    if (available_width <= 0 || available_height <= 0) {
        return;
    }

    // Never enlarge the picture; shrink it, keeping its aspect ratio, until the window fits.
    const double fit = std::min({
        1.0,
        static_cast<double>(available_width) / stream_width,
        static_cast<double>(available_height) / stream_height,
    });
    const int client_width = static_cast<int>(stream_width * fit);
    const int client_height = static_cast<int>(stream_height * fit);
    const int width = client_width + overhead.cx;
    const int height = client_height + overhead.cy;
    SetWindowPos(
        handle(),
        nullptr,
        work.left + (((work.right - work.left) - width) / 2),
        work.top + (((work.bottom - work.top) - height) / 2),
        width,
        height,
        SWP_NOZORDER | SWP_NOACTIVATE
    );
}

void StreamWindow::add_button(OverlayButton::Look look, std::function<void()> Events::* event) {
    auto button = OverlayButton::create(handle(), std::move(look), [this, event] {
        m_input.release_all();
        if (m_events.*event) {
            (m_events.*event)();
        }
    });
    if (button) {
        m_buttons.push_back(std::move(*button));
    } else {
        log::warning("a button over the picture is missing: {}", button.error().describe());
    }
}

void StreamWindow::on_dropped(std::vector<std::filesystem::path> files, POINT screen) {
    if (ScreenToClient(handle(), &screen) == FALSE) {
        return;
    }
    if (const auto position = m_input.position_at(screen); position && m_events.dropped) {
        m_events.dropped(std::move(files), *position);
    }
}

void StreamWindow::move_overlays() {
    if (m_banner) {
        m_banner->follow_owner();
    }
    for (const auto& button : m_buttons) {
        button->follow_owner();
    }
}

std::optional<LRESULT> StreamWindow::on_message(UINT message, WPARAM wparam, LPARAM lparam) {
    ui::theme::follow_changes(handle(), message, lparam); // the title bar, out of full screen
    if (auto handled = m_input.handle(handle(), message, wparam, lparam)) {
        return handled;
    }
    switch (message) {
        case k_toggle_full_screen:
            toggle_full_screen();
            return 0;
        case WM_SETCURSOR:
            if (LOWORD(lparam) == HTCLIENT) {
                SetCursor(current_cursor());
                return TRUE;
            }
            return std::nullopt; // the frame's resize arrows and so on
        case WM_ERASEBKGND:
            return 1; // the swap chain covers the whole client area
        case WM_PAINT: {
            // Nothing to draw with GDI; validate so Windows stops asking.
            ValidateRect(handle(), nullptr);
            return 0;
        }
        case WM_SIZE:
            if (wparam != SIZE_MINIMIZED) {
                m_input.set_window_size(LOWORD(lparam), HIWORD(lparam));
                if (m_events.resized) {
                    m_events.resized(LOWORD(lparam), HIWORD(lparam));
                }
            }
            move_overlays();
            return 0;
        case WM_MOVE:
            move_overlays();
            return 0;
        case WM_GETMINMAXINFO: {
            // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast,performance-no-int-to-ptr)
            auto* const limits = reinterpret_cast<MINMAXINFO*>(lparam);
            const SIZE overhead = frame_overhead(dpi());
            limits->ptMinTrackSize.x = scale(k_min_width) + overhead.cx;
            limits->ptMinTrackSize.y = scale(k_min_height) + overhead.cy;
            return 0;
        }
        case WM_DPICHANGED: {
            // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast,performance-no-int-to-ptr)
            const auto* suggested = reinterpret_cast<const RECT*>(lparam);
            SetWindowPos(
                handle(),
                nullptr,
                suggested->left,
                suggested->top,
                suggested->right - suggested->left,
                suggested->bottom - suggested->top,
                SWP_NOZORDER | SWP_NOACTIVATE
            );
            apply_cursor_shape(); // the pointer's size follows the new scaling
            return 0;
        }
        case WM_CLOSE:
            if (m_events.close_requested) {
                m_events.close_requested();
            }
            return 0;
        default:
            return std::nullopt;
    }
}

} // namespace viewport::client

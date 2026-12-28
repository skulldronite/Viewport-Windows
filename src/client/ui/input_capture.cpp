#include "client/ui/input_capture.hpp"

#include <windows.h>

#include <windowsx.h>

#include <algorithm>
#include <iterator>
#include <optional>
#include <span>
#include <utility>
#include <variant>
#include <vector>

#include "client/input/hook_key_rule.hpp"
#include "client/input/input_mapping.hpp"
#include "client/input/local_keys.hpp"
#include "client/video/letterbox.hpp"
#include "protocol/input_events.hpp"

namespace viewport::client {

namespace {

constexpr std::uint8_t k_ctrl_scan_code = 0x1D;
constexpr std::uint8_t k_alt_scan_code = 0x38;
constexpr DWORD k_scan_code_mask = 0xFF;

[[nodiscard]] bool is_down(int virtual_key) noexcept {
    return GetKeyState(virtual_key) < 0;
}

[[nodiscard]] POINT point_from(LPARAM lparam) noexcept {
    return POINT{.x = GET_X_LPARAM(lparam), .y = GET_Y_LPARAM(lparam)};
}

} // namespace

InputCapture::InputCapture(int picture_width, int picture_height)
    : m_picture_width{static_cast<float>(picture_width)},
      m_picture_height{static_cast<float>(picture_height)} {}

void InputCapture::set_window_size(UINT width, UINT height) noexcept {
    m_window_width = width;
    m_window_height = height;
    m_picture = fit_picture(
        static_cast<float>(width),
        static_cast<float>(height),
        m_picture_width,
        m_picture_height,
        m_enlarge
    );
}

void InputCapture::set_picture_size(int picture_width, int picture_height) noexcept {
    m_picture_width = static_cast<float>(picture_width);
    m_picture_height = static_cast<float>(picture_height);
    set_window_size(m_window_width, m_window_height);
}

void InputCapture::set_enlarge(bool enabled) noexcept {
    m_enlarge = enabled;
    set_window_size(m_window_width, m_window_height);
}

std::optional<LRESULT>
InputCapture::handle(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    switch (message) {
        case WM_KEYDOWN:
        case WM_KEYUP:
        case WM_SYSKEYDOWN:
        case WM_SYSKEYUP:
            if (m_local_volume_keys && is_volume_key(wparam)) {
                return std::nullopt; // Windows turns it into a volume change here
            }
            return on_key(message, wparam, lparam);
        case WM_SYSCHAR:
        case WM_SYSDEADCHAR:
            return 0; // the key already went to the host; no menu, no beep
        case WM_MOUSEMOVE:
            on_mouse_move(point_from(lparam));
            return 0;
        case WM_MOUSEWHEEL:
        case WM_MOUSEHWHEEL:
            if (const auto delta = GET_WHEEL_DELTA_WPARAM(wparam); delta != 0) {
                send(protocol::MouseWheel{.delta = delta, .horizontal = message == WM_MOUSEHWHEEL});
            }
            return 0;
        case WM_KILLFOCUS:
        case WM_CANCELMODE:
            release_all();
            return std::nullopt; // let Windows finish its own handling
        case WM_CAPTURECHANGED: {
            // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast,performance-no-int-to-ptr)
            const auto* const gaining = reinterpret_cast<const HWND__*>(lparam);
            if (gaining != window && !m_buttons_down.empty()) {
                release_all(); // something else took the mouse mid-drag
            }
            return 0;
        }
        default:
            break;
    }
    if (const auto button = button_event_from_message(message, wparam)) {
        on_button(window, *button, point_from(lparam));
        // X buttons must report TRUE; the others 0.
        return message == WM_XBUTTONDOWN || message == WM_XBUTTONUP ? TRUE : 0;
    }
    return std::nullopt;
}

LRESULT InputCapture::on_key(UINT message, WPARAM wparam, LPARAM lparam) {
    const bool pressed = message == WM_KEYDOWN || message == WM_SYSKEYDOWN;
    if (wparam == VK_RETURN) {
        if (pressed && is_down(VK_CONTROL) && is_down(VK_MENU)) {
            m_swallow_enter_release = true;
            if (m_events.toggle_full_screen) {
                m_events.toggle_full_screen();
            }
            return 0;
        }
        if (!pressed && std::exchange(m_swallow_enter_release, false)) {
            return 0;
        }
    }
    const auto key = key_event_from_message(message, wparam, lparam);
    if (!key) {
        return 0;
    }
    if (wparam == VK_SNAPSHOT && !pressed
        && !m_keys_down.contains({key->scan_code, key->extended})) {
        // Windows only reports Print Screen's release to windows; send the press first.
        const protocol::KeyEvent press{
            .scan_code = key->scan_code,
            .extended = key->extended,
            .pressed = true,
        };
        forward_key(press);
    }
    forward_key(*key);
    return 0;
}

bool InputCapture::on_hook_key(const KBDLLHOOKSTRUCT& key, bool window_in_front) {
    if ((key.flags & static_cast<DWORD>(LLKHF_INJECTED)) != 0) {
        return false; // synthesised by some program on this laptop; leave it alone
    }
    if (m_local_volume_keys && is_volume_key(key.vkCode)) {
        return false; // this laptop's own volume
    }
    const protocol::KeyEvent event{
        .scan_code = static_cast<std::uint8_t>(key.scanCode & k_scan_code_mask),
        .extended = (key.flags & static_cast<DWORD>(LLKHF_EXTENDED)) != 0,
        .pressed = (key.flags & static_cast<DWORD>(LLKHF_UP)) == 0,
    };
    if (event.scan_code == 0) {
        return false; // nothing to send; Windows sees both its press and its release
    }
    // Inside the hook, Windows' key state still describes the moment before this event: it says
    // whether Windows saw this key go down (see hook_key_rule.hpp).
    const bool swallow = hook_swallows(
        HookKey{
            .pressed = event.pressed,
            .window_in_front = window_in_front,
            .windows_holds_key = GetAsyncKeyState(static_cast<int>(key.vkCode)) < 0,
        }
    );
    if (event.pressed && !window_in_front) {
        return swallow; // typed into another window
    }
    if (key.vkCode == VK_RETURN) {
        // The hook swallows Ctrl and Alt, so Windows' key state cannot be asked: use ours.
        if (event.pressed && host_holds(k_ctrl_scan_code) && host_holds(k_alt_scan_code)) {
            m_swallow_enter_release = true;
            if (m_events.toggle_full_screen) {
                m_events.toggle_full_screen();
            }
            return swallow;
        }
        if (!event.pressed && std::exchange(m_swallow_enter_release, false)) {
            return swallow;
        }
    }
    forward_key(event); // a release goes to the host only if the host holds the key
    return swallow;
}

bool InputCapture::host_holds(std::uint8_t scan_code) const {
    return m_keys_down.contains({scan_code, false}) || m_keys_down.contains({scan_code, true});
}

void InputCapture::forward_key(const protocol::KeyEvent& key) {
    const auto id = std::make_pair(key.scan_code, key.extended);
    if (key.pressed) {
        m_keys_down.insert(id); // repeats are forwarded too: injected keys do not auto-repeat
    } else if (m_keys_down.erase(id) == 0) {
        return; // never pressed here (e.g. held before the window had focus)
    }
    send(key);
}

std::optional<protocol::MouseMove> InputCapture::position_at(POINT client) const {
    return pointer_position(client, m_picture, true);
}

void InputCapture::on_mouse_move(POINT point) {
    const auto position = pointer_position(point, m_picture, !m_buttons_down.empty());
    if (!position || position == m_last_position) {
        return;
    }
    m_last_position = position;
    send(*position);
}

void InputCapture::on_button(HWND window, const protocol::MouseButtonEvent& button, POINT point) {
    if (button.pressed) {
        const auto position = pointer_position(point, m_picture, false);
        if (!position) {
            return; // a click on the black bars around the picture
        }
        if (position != m_last_position) {
            m_last_position = position;
            send(*position); // the click lands exactly where it was made
        }
        if (m_buttons_down.empty()) {
            SetCapture(window);
        }
        m_buttons_down.insert(button.button);
        send(button);
        return;
    }
    if (m_buttons_down.erase(button.button) == 0) {
        return; // pressed before the window saw it
    }
    send(button);
    if (m_buttons_down.empty() && GetCapture() == window) {
        ReleaseCapture();
    }
}

void InputCapture::release_all() {
    std::vector<protocol::InputEvent> releases;
    releases.reserve(m_keys_down.size() + m_buttons_down.size());
    for (const auto& [scan_code, extended] : m_keys_down) {
        releases.emplace_back(
            protocol::KeyEvent{.scan_code = scan_code, .extended = extended, .pressed = false}
        );
    }
    std::ranges::transform(m_buttons_down, std::back_inserter(releases), [](const auto button) {
        return protocol::InputEvent{protocol::MouseButtonEvent{.button = button, .pressed = false}};
    });
    const bool had_buttons = !m_buttons_down.empty();
    m_keys_down.clear();
    m_buttons_down.clear();
    m_swallow_enter_release = false;
    if (!releases.empty() && m_events.send) {
        m_events.send(releases);
    }
    if (had_buttons) {
        ReleaseCapture();
    }
}

void InputCapture::send(const protocol::InputEvent& event) {
    if (m_events.send) {
        m_events.send(std::span{&event, 1});
    }
}

} // namespace viewport::client

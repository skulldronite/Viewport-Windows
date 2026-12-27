#include "host/input/input_injector.hpp"

#include <windows.h>

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <mutex>
#include <span>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "common/log.hpp"
#include "host/system/input_desktop.hpp"
#include "protocol/input_events.hpp"

// INPUT is a C union selected by its `type` field; every access below matches the type it sets.
// NOLINTBEGIN(cppcoreguidelines-pro-type-union-access)

namespace viewport::host {

namespace {

/// The top of MouseMove's (and SendInput's) absolute coordinate range.
constexpr LONG k_absolute_max = 65'535;
/// Windows reports Pause and Num Lock with the same scan code; the extended bit tells them apart.
constexpr std::uint8_t k_pause_scan_code = 0x45;

[[nodiscard]] INPUT keyboard_input(const protocol::KeyEvent& key) noexcept {
    INPUT input{};
    input.type = INPUT_KEYBOARD;
    const DWORD release = key.pressed ? 0U : static_cast<DWORD>(KEYEVENTF_KEYUP);
    if (key.scan_code == k_pause_scan_code) {
        // SendInput cannot produce Pause's E1 prefix from a scan code, and scan code 0x45 alone
        // means Num Lock to it; both are sent as virtual keys instead.
        input.ki.wVk = key.extended ? VK_NUMLOCK : VK_PAUSE;
        input.ki.dwFlags =
            release | (key.extended ? static_cast<DWORD>(KEYEVENTF_EXTENDEDKEY) : 0U);
        return input;
    }
    input.ki.wScan = key.scan_code;
    input.ki.dwFlags = static_cast<DWORD>(KEYEVENTF_SCANCODE) | release
                       | (key.extended ? static_cast<DWORD>(KEYEVENTF_EXTENDEDKEY) : 0U);
    return input;
}

/// Maps 0..65535 across `span` pixels starting at `origin`, then into 0..65535 across the
/// virtual desktop `[virtual_origin, virtual_origin + virtual_span)`.
[[nodiscard]] LONG to_virtual_absolute(
    std::uint16_t value, LONG origin, LONG span, LONG virtual_origin, LONG virtual_span
) noexcept {
    const LONG pixel = origin + MulDiv(value, std::max(span - 1, LONG{0}), k_absolute_max);
    return MulDiv(pixel - virtual_origin, k_absolute_max, std::max(virtual_span - 1, LONG{1}));
}

[[nodiscard]] INPUT
move_input(const protocol::MouseMove& move, const DesktopGeometry& desktop) noexcept {
    const RECT& screen = desktop.captured;
    const RECT& all = desktop.virtual_desktop;
    INPUT input{};
    input.type = INPUT_MOUSE;
    input.mi.dx = to_virtual_absolute(
        move.x, screen.left, screen.right - screen.left, all.left, all.right - all.left
    );
    input.mi.dy = to_virtual_absolute(
        move.y, screen.top, screen.bottom - screen.top, all.top, all.bottom - all.top
    );
    input.mi.dwFlags = static_cast<DWORD>(MOUSEEVENTF_MOVE)
                       | static_cast<DWORD>(MOUSEEVENTF_ABSOLUTE)
                       | static_cast<DWORD>(MOUSEEVENTF_VIRTUALDESK);
    return input;
}

[[nodiscard]] INPUT button_input(const protocol::MouseButtonEvent& event) noexcept {
    INPUT input{};
    input.type = INPUT_MOUSE;
    const bool down = event.pressed;
    switch (event.button) {
        case protocol::MouseButton::Left:
            input.mi.dwFlags = down ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP;
            break;
        case protocol::MouseButton::Right:
            input.mi.dwFlags = down ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_RIGHTUP;
            break;
        case protocol::MouseButton::Middle:
            input.mi.dwFlags = down ? MOUSEEVENTF_MIDDLEDOWN : MOUSEEVENTF_MIDDLEUP;
            break;
        case protocol::MouseButton::X1:
        case protocol::MouseButton::X2:
            input.mi.dwFlags = down ? MOUSEEVENTF_XDOWN : MOUSEEVENTF_XUP;
            input.mi.mouseData = event.button == protocol::MouseButton::X1 ? XBUTTON1 : XBUTTON2;
            break;
    }
    return input;
}

[[nodiscard]] INPUT wheel_input(const protocol::MouseWheel& wheel) noexcept {
    INPUT input{};
    input.type = INPUT_MOUSE;
    input.mi.dwFlags = wheel.horizontal ? MOUSEEVENTF_HWHEEL : MOUSEEVENTF_WHEEL;
    // mouseData is a DWORD holding a signed delta.
    input.mi.mouseData = static_cast<DWORD>(static_cast<std::int32_t>(wheel.delta));
    return input;
}

} // namespace

DesktopGeometry current_desktop_geometry() noexcept {
    DesktopGeometry geometry{};
    MONITORINFO monitor{};
    monitor.cbSize = sizeof(monitor);
    if (GetMonitorInfoW(MonitorFromPoint(POINT{.x = 0, .y = 0}, MONITOR_DEFAULTTOPRIMARY), &monitor)
        != FALSE) {
        geometry.captured = monitor.rcMonitor;
    }
    const int left = GetSystemMetrics(SM_XVIRTUALSCREEN);
    const int top = GetSystemMetrics(SM_YVIRTUALSCREEN);
    geometry.virtual_desktop = RECT{
        .left = left,
        .top = top,
        .right = left + GetSystemMetrics(SM_CXVIRTUALSCREEN),
        .bottom = top + GetSystemMetrics(SM_CYVIRTUALSCREEN),
    };
    return geometry;
}

INPUT to_native_input(const protocol::InputEvent& event, const DesktopGeometry& desktop) {
    return std::visit(
        [&desktop](const auto& alternative) -> INPUT {
            using Event = std::decay_t<decltype(alternative)>;
            if constexpr (std::is_same_v<Event, protocol::KeyEvent>) {
                return keyboard_input(alternative);
            } else if constexpr (std::is_same_v<Event, protocol::MouseMove>) {
                return move_input(alternative, desktop);
            } else if constexpr (std::is_same_v<Event, protocol::MouseButtonEvent>) {
                return button_input(alternative);
            } else {
                return wheel_input(alternative);
            }
        },
        event
    );
}

InputInjector::InputInjector(Sender sender, GeometrySource geometry)
    : m_sender{std::move(sender)}, m_geometry{std::move(geometry)} {}

UINT InputInjector::send_to_windows(std::span<INPUT> inputs) noexcept {
    follow_input_desktop(); // UAC and lock screens have a desktop of their own
    return SendInput(static_cast<UINT>(inputs.size()), inputs.data(), sizeof(INPUT));
}

void InputInjector::apply(std::span<const protocol::InputEvent> events) {
    if (events.empty()) {
        return;
    }
    const DesktopGeometry desktop = m_geometry();
    std::vector<INPUT> inputs;
    inputs.reserve(events.size());
    const std::scoped_lock lock{m_mutex};
    for (const auto& event : events) {
        inputs.push_back(to_native_input(event, desktop));
        track(event);
    }
    send(inputs);
}

void InputInjector::release_all() {
    const std::scoped_lock lock{m_mutex};
    std::vector<INPUT> inputs;
    for (const auto& [scan_code, extended] : m_keys_down) {
        const protocol::KeyEvent release{
            .scan_code = scan_code,
            .extended = extended,
            .pressed = false,
        };
        inputs.push_back(keyboard_input(release));
    }
    std::ranges::transform(m_buttons_down, std::back_inserter(inputs), [](const auto button) {
        return button_input(protocol::MouseButtonEvent{.button = button, .pressed = false});
    });
    m_keys_down.clear();
    m_buttons_down.clear();
    if (!inputs.empty()) {
        log::info("released {} held keys and buttons", inputs.size());
        send(inputs);
    }
}

void InputInjector::track(const protocol::InputEvent& event) {
    if (const auto* key = std::get_if<protocol::KeyEvent>(&event)) {
        const auto id = std::make_pair(key->scan_code, key->extended);
        if (key->pressed) {
            m_keys_down.insert(id);
        } else {
            m_keys_down.erase(id);
        }
    } else if (const auto* button = std::get_if<protocol::MouseButtonEvent>(&event)) {
        if (button->pressed) {
            m_buttons_down.insert(button->button);
        } else {
            m_buttons_down.erase(button->button);
        }
    }
}

void InputInjector::send(std::vector<INPUT>& inputs) {
    const UINT accepted = m_sender(inputs);
    if (accepted != inputs.size()) {
        // Typically UIPI: the foreground window belongs to a more privileged process, or the
        // secure desktop is active. The SYSTEM agent (Phase 7) removes this limit.
        log::debug("SendInput accepted {} of {} events", accepted, inputs.size());
    }
}

} // namespace viewport::host

// NOLINTEND(cppcoreguidelines-pro-type-union-access)

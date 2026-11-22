#include "client/input/input_mapping.hpp"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>

#include "client/video/letterbox.hpp"
#include "protocol/input_events.hpp"

namespace viewport::client {

namespace {

/// Key message lParam layout: bits 16-23 scan code, bit 24 extended key.
constexpr unsigned k_scan_code_shift = 16;
constexpr unsigned k_extended_bit = 24;
constexpr std::uint64_t k_byte_mask = 0xFF;
/// MapVirtualKeyW(..., MAPVK_VK_TO_VSC_EX) marks extended keys with 0xE0 or 0xE1 in the high byte.
constexpr UINT k_extended_prefix_mask = 0xFF00;
constexpr unsigned k_prefix_shift = 8;
constexpr float k_absolute_max = 65'535.0F;

[[nodiscard]] bool is_key_message(UINT message) noexcept {
    return message == WM_KEYDOWN || message == WM_KEYUP || message == WM_SYSKEYDOWN
           || message == WM_SYSKEYUP;
}

/// A pixel covers x..x+1; the pointer is taken to be at its centre.
constexpr float k_pixel_centre = 0.5F;

/// Maps a fraction of the picture (0..1, clamped) onto 0..65535.
[[nodiscard]] std::uint16_t to_absolute(float fraction) noexcept {
    return static_cast<std::uint16_t>(
        std::lround(std::clamp(fraction, 0.0F, 1.0F) * k_absolute_max)
    );
}

} // namespace

std::optional<protocol::KeyEvent>
key_event_from_message(UINT message, WPARAM wparam, LPARAM lparam) {
    if (!is_key_message(message)) {
        return std::nullopt;
    }
    const bool pressed = message == WM_KEYDOWN || message == WM_SYSKEYDOWN;
    const auto bits = static_cast<std::uint64_t>(lparam);
    auto scan_code = static_cast<std::uint8_t>((bits >> k_scan_code_shift) & k_byte_mask);
    bool extended = ((bits >> k_extended_bit) & 1U) != 0;
    if (scan_code == 0) {
        // Some keys (often media keys) arrive without a scan code; ask Windows for one.
        const UINT mapped = MapVirtualKeyW(static_cast<UINT>(wparam), MAPVK_VK_TO_VSC_EX);
        scan_code = static_cast<std::uint8_t>(mapped & static_cast<UINT>(k_byte_mask));
        extended = (mapped & k_extended_prefix_mask) >> k_prefix_shift != 0;
    }
    if (scan_code == 0) {
        return std::nullopt;
    }
    return protocol::KeyEvent{.scan_code = scan_code, .extended = extended, .pressed = pressed};
}

std::optional<protocol::MouseMove>
pointer_position(POINT point, const PictureRect& picture, bool clamp) noexcept {
    if (picture.width <= 0.0F || picture.height <= 0.0F) {
        return std::nullopt;
    }
    const float x = (static_cast<float>(point.x) + k_pixel_centre - picture.left) / picture.width;
    const float y = (static_cast<float>(point.y) + k_pixel_centre - picture.top) / picture.height;
    const bool inside = x >= 0.0F && x <= 1.0F && y >= 0.0F && y <= 1.0F;
    if (!inside && !clamp) {
        return std::nullopt;
    }
    return protocol::MouseMove{.x = to_absolute(x), .y = to_absolute(y)};
}

std::optional<protocol::MouseButtonEvent>
button_event_from_message(UINT message, WPARAM wparam) noexcept {
    using protocol::MouseButton;
    switch (message) {
        case WM_LBUTTONDOWN:
        case WM_LBUTTONUP:
            return protocol::MouseButtonEvent{
                .button = MouseButton::Left,
                .pressed = message == WM_LBUTTONDOWN,
            };
        case WM_RBUTTONDOWN:
        case WM_RBUTTONUP:
            return protocol::MouseButtonEvent{
                .button = MouseButton::Right,
                .pressed = message == WM_RBUTTONDOWN,
            };
        case WM_MBUTTONDOWN:
        case WM_MBUTTONUP:
            return protocol::MouseButtonEvent{
                .button = MouseButton::Middle,
                .pressed = message == WM_MBUTTONDOWN,
            };
        case WM_XBUTTONDOWN:
        case WM_XBUTTONUP:
            return protocol::MouseButtonEvent{
                .button =
                    GET_XBUTTON_WPARAM(wparam) == XBUTTON1 ? MouseButton::X1 : MouseButton::X2,
                .pressed = message == WM_XBUTTONDOWN,
            };
        default:
            return std::nullopt;
    }
}

} // namespace viewport::client

// Input events sent from the client to the host inside input datagrams.
//
// Wire format of one event: u8 type, then that type's payload. A datagram carries several
// events; its framing (sequence numbers, acknowledgements) belongs to the input transport.

#pragma once

#include <cstdint>
#include <optional>
#include <variant>

#include "common/byte_io.hpp"

namespace viewport::protocol {

enum class MouseButton : std::uint8_t {
    Left = 1,
    Right = 2,
    Middle = 3,
    X1 = 4,
    X2 = 5,
};

/// A key press or release identified by its hardware scan code, so the host's keyboard layout
/// (not the client's) decides which character it produces.
struct KeyEvent {
    std::uint8_t scan_code = 0; ///< Set 1 scan code; never 0.
    bool extended = false;      ///< E0-prefixed key: right Ctrl/Alt, arrows, Win, numpad Enter...
    bool pressed = false;

    bool operator==(const KeyEvent&) const = default;
};

/// Absolute pointer position over the host's whole desktop: 0 is left/top, 65535 right/bottom.
struct MouseMove {
    std::uint16_t x = 0;
    std::uint16_t y = 0;

    bool operator==(const MouseMove&) const = default;
};

struct MouseButtonEvent {
    MouseButton button = MouseButton::Left;
    bool pressed = false;

    bool operator==(const MouseButtonEvent&) const = default;
};

/// Wheel rotation in Windows units: 120 is one notch; touchpads send smaller, smoother steps.
struct MouseWheel {
    std::int16_t delta = 0; ///< Never 0. Positive: away from the user / to the right.
    bool horizontal = false;

    bool operator==(const MouseWheel&) const = default;
};

using InputEvent = std::variant<KeyEvent, MouseMove, MouseButtonEvent, MouseWheel>;

/// A key (other than Ctrl, Shift, Alt or Win) or button going down, or a wheel step: the input
/// that visibly changes the host's screen. Releases, modifiers and pointer moves usually change
/// nothing in the picture, so a latency measurement started by them would wait for an unrelated
/// change. For latency diagnostics only.
[[nodiscard]] inline bool is_press(const InputEvent& event) noexcept {
    if (const auto* key = std::get_if<KeyEvent>(&event)) {
        // Set 1 scan codes: Ctrl, left and right Shift, Alt (each side), left and right Win.
        constexpr std::uint8_t k_ctrl = 0x1D;
        constexpr std::uint8_t k_left_shift = 0x2A;
        constexpr std::uint8_t k_right_shift = 0x36;
        constexpr std::uint8_t k_alt = 0x38;
        constexpr std::uint8_t k_left_win = 0x5B;
        constexpr std::uint8_t k_right_win = 0x5C;
        const std::uint8_t code = key->scan_code;
        const bool modifier = code == k_ctrl || code == k_left_shift || code == k_right_shift
                              || code == k_alt || code == k_left_win || code == k_right_win;
        return key->pressed && !modifier;
    }
    if (const auto* button = std::get_if<MouseButtonEvent>(&event)) {
        return button->pressed;
    }
    return std::holds_alternative<MouseWheel>(event);
}

/// Appends one event. The event must be valid (as decode_input_event would accept).
void encode_input_event(ByteWriter& writer, const InputEvent& event);

/// Reads one event. Returns std::nullopt for anything malformed; the reader's position is then
/// unspecified and the rest of the datagram must be discarded.
[[nodiscard]] std::optional<InputEvent> decode_input_event(ByteReader& reader);

} // namespace viewport::protocol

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

/// Appends one event. The event must be valid (as decode_input_event would accept).
void encode_input_event(ByteWriter& writer, const InputEvent& event);

/// Reads one event. Returns std::nullopt for anything malformed; the reader's position is then
/// unspecified and the rest of the datagram must be discarded.
[[nodiscard]] std::optional<InputEvent> decode_input_event(ByteReader& reader);

} // namespace viewport::protocol

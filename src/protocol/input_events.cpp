#include "protocol/input_events.hpp"

#include <cstdint>
#include <optional>
#include <utility>
#include <variant>

#include "common/byte_io.hpp"

namespace viewport::protocol {

namespace {

enum class InputEventType : std::uint8_t {
    Key = 1,
    MouseMove = 2,
    MouseButton = 3,
    MouseWheel = 4,
};

constexpr std::uint8_t k_key_pressed_bit = 1U << 0U;
constexpr std::uint8_t k_key_extended_bit = 1U << 1U;
constexpr std::uint8_t k_known_key_bits = k_key_pressed_bit | k_key_extended_bit;

void write_type(ByteWriter& writer, InputEventType type) {
    writer.write(std::to_underlying(type));
}

void write_event(ByteWriter& writer, const KeyEvent& event) {
    std::uint8_t flags = 0;
    if (event.pressed) {
        flags |= k_key_pressed_bit;
    }
    if (event.extended) {
        flags |= k_key_extended_bit;
    }
    write_type(writer, InputEventType::Key);
    writer.write(event.scan_code);
    writer.write(flags);
}

void write_event(ByteWriter& writer, const MouseMove& event) {
    write_type(writer, InputEventType::MouseMove);
    writer.write(event.x);
    writer.write(event.y);
}

void write_event(ByteWriter& writer, const MouseButtonEvent& event) {
    write_type(writer, InputEventType::MouseButton);
    writer.write(std::to_underlying(event.button));
    writer.write_bool(event.pressed);
}

void write_event(ByteWriter& writer, const MouseWheel& event) {
    write_type(writer, InputEventType::MouseWheel);
    writer.write(event.delta);
    writer.write_bool(event.horizontal);
}

[[nodiscard]] std::optional<MouseButton> read_button(ByteReader& reader) noexcept {
    const auto raw = reader.read<std::uint8_t>();
    if (!raw) {
        return std::nullopt;
    }
    switch (*raw) {
        case std::to_underlying(MouseButton::Left):
            return MouseButton::Left;
        case std::to_underlying(MouseButton::Right):
            return MouseButton::Right;
        case std::to_underlying(MouseButton::Middle):
            return MouseButton::Middle;
        case std::to_underlying(MouseButton::X1):
            return MouseButton::X1;
        case std::to_underlying(MouseButton::X2):
            return MouseButton::X2;
        default:
            return std::nullopt;
    }
}

[[nodiscard]] std::optional<InputEvent> read_key(ByteReader& reader) noexcept {
    const auto scan_code = reader.read<std::uint8_t>();
    const auto flags = reader.read<std::uint8_t>();
    if (!scan_code || !flags || *scan_code == 0) {
        return std::nullopt;
    }
    if ((*flags | k_known_key_bits) != k_known_key_bits) {
        return std::nullopt;
    }
    return KeyEvent{
        .scan_code = *scan_code,
        .extended = (*flags & k_key_extended_bit) != 0,
        .pressed = (*flags & k_key_pressed_bit) != 0,
    };
}

[[nodiscard]] std::optional<InputEvent> read_move(ByteReader& reader) noexcept {
    const auto x = reader.read<std::uint16_t>();
    const auto y = reader.read<std::uint16_t>();
    if (!x || !y) {
        return std::nullopt;
    }
    return MouseMove{.x = *x, .y = *y};
}

[[nodiscard]] std::optional<InputEvent> read_button_event(ByteReader& reader) noexcept {
    const auto button = read_button(reader);
    const auto pressed = reader.read_bool();
    if (!button || !pressed) {
        return std::nullopt;
    }
    return MouseButtonEvent{.button = *button, .pressed = *pressed};
}

[[nodiscard]] std::optional<InputEvent> read_wheel(ByteReader& reader) noexcept {
    const auto delta = reader.read<std::int16_t>();
    const auto horizontal = reader.read_bool();
    if (!delta || !horizontal || *delta == 0) {
        return std::nullopt;
    }
    return MouseWheel{.delta = *delta, .horizontal = *horizontal};
}

} // namespace

void encode_input_event(ByteWriter& writer, const InputEvent& event) {
    std::visit([&writer](const auto& alternative) { write_event(writer, alternative); }, event);
}

std::optional<InputEvent> decode_input_event(ByteReader& reader) {
    const auto type = reader.read<std::uint8_t>();
    if (!type) {
        return std::nullopt;
    }
    switch (*type) {
        case std::to_underlying(InputEventType::Key):
            return read_key(reader);
        case std::to_underlying(InputEventType::MouseMove):
            return read_move(reader);
        case std::to_underlying(InputEventType::MouseButton):
            return read_button_event(reader);
        case std::to_underlying(InputEventType::MouseWheel):
            return read_wheel(reader);
        default:
            return std::nullopt;
    }
}

} // namespace viewport::protocol

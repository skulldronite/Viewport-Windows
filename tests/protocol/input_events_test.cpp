#include "protocol/input_events.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <optional>
#include <utility>
#include <vector>

#include "common/byte_io.hpp"

namespace viewport::protocol {
namespace {

[[nodiscard]] std::vector<std::byte> bytes_of(std::initializer_list<unsigned> values) {
    std::vector<std::byte> result;
    std::ranges::transform(values, std::back_inserter(result), [](unsigned value) {
        return static_cast<std::byte>(value);
    });
    return result;
}

[[nodiscard]] std::vector<std::byte> encode(const InputEvent& event) {
    ByteWriter writer;
    encode_input_event(writer, event);
    return std::move(writer).take();
}

[[nodiscard]] std::optional<InputEvent> decode(const std::vector<std::byte>& bytes) {
    ByteReader reader{bytes};
    auto event = decode_input_event(reader);
    if (event && !reader.empty()) {
        return std::nullopt;
    }
    return event;
}

TEST(InputEventsTest, EveryEventRoundTrips) {
    const std::vector<InputEvent> events{
        KeyEvent{.scan_code = 0x1E, .extended = false, .pressed = true},
        KeyEvent{.scan_code = 0x5B, .extended = true, .pressed = false},
        MouseMove{.x = 0, .y = std::numeric_limits<std::uint16_t>::max()},
        MouseButtonEvent{.button = MouseButton::X2, .pressed = true},
        MouseWheel{.delta = -120, .horizontal = false},
        MouseWheel{.delta = 7, .horizontal = true},
    };
    for (const auto& event : events) {
        const auto decoded = decode(encode(event));
        ASSERT_TRUE(decoded.has_value());
        EXPECT_EQ(*decoded, event);
    }
}

TEST(InputEventsTest, KeyEventWireLayoutIsStable) {
    const auto encoded = encode(KeyEvent{.scan_code = 0x5B, .extended = true, .pressed = true});
    EXPECT_EQ(encoded, bytes_of({0x01, 0x5B, 0x03}));
}

TEST(InputEventsTest, SeveralEventsDecodeInOrderFromOneBuffer) {
    const InputEvent move = MouseMove{.x = 100, .y = 200};
    const InputEvent click = MouseButtonEvent{.button = MouseButton::Left, .pressed = true};
    const InputEvent enter = KeyEvent{.scan_code = 0x1C, .extended = false, .pressed = true};

    ByteWriter writer;
    encode_input_event(writer, move);
    encode_input_event(writer, click);
    encode_input_event(writer, enter);

    ByteReader reader{writer.view()};
    EXPECT_EQ(decode_input_event(reader), move);
    EXPECT_EQ(decode_input_event(reader), click);
    EXPECT_EQ(decode_input_event(reader), enter);
    EXPECT_TRUE(reader.empty());
}

TEST(InputEventsTest, RejectsUnknownTypeAndEmptyInput) {
    EXPECT_FALSE(decode({}).has_value());
    EXPECT_FALSE(decode(bytes_of({0x00})).has_value());
    EXPECT_FALSE(decode(bytes_of({0x09, 0x00, 0x00})).has_value());
}

TEST(InputEventsTest, RejectsInvalidKeyEvents) {
    EXPECT_FALSE(decode(bytes_of({0x01, 0x00, 0x01})).has_value()); // scan code 0
    EXPECT_FALSE(decode(bytes_of({0x01, 0x1E, 0x04})).has_value()); // unknown flag bit
    EXPECT_FALSE(decode(bytes_of({0x01, 0x1E})).has_value());       // truncated
}

TEST(InputEventsTest, RejectsInvalidMouseEvents) {
    EXPECT_FALSE(decode(bytes_of({0x02, 0x01, 0x00, 0x02})).has_value()); // truncated move
    EXPECT_FALSE(decode(bytes_of({0x03, 0x00, 0x01})).has_value());       // button 0
    EXPECT_FALSE(decode(bytes_of({0x03, 0x06, 0x01})).has_value());       // unknown button
    EXPECT_FALSE(decode(bytes_of({0x03, 0x01, 0x02})).has_value());       // bool not 0/1
    EXPECT_FALSE(decode(bytes_of({0x04, 0x00, 0x00, 0x00})).has_value()); // zero wheel delta
}

} // namespace
} // namespace viewport::protocol

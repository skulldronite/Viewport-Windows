#include "protocol/input_packet.hpp"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <vector>

#include "common/byte_io.hpp"
#include "protocol/input_events.hpp"

namespace viewport::protocol {
namespace {

[[nodiscard]] InputPacket sample_packet() {
    return InputPacket{
        .first_sequence = 41,
        .events = {
            MouseMove{.x = 100, .y = 200},
            MouseButtonEvent{.button = MouseButton::Left, .pressed = true},
            KeyEvent{.scan_code = 0x1D, .extended = true, .pressed = true},
            MouseWheel{.delta = -15, .horizontal = false},
        },
    };
}

TEST(InputPacketTest, PacketRoundTrips) {
    const InputPacket packet = sample_packet();
    const auto decoded = decode_input_packet(encode_input_packet(packet));
    ASSERT_TRUE(decoded.has_value());
    EXPECT_EQ(*decoded, packet);
}

TEST(InputPacketTest, HeaderIsSequenceThenCount) {
    const auto bytes = encode_input_packet(sample_packet());
    ASSERT_GE(bytes.size(), k_input_packet_header_size);
    EXPECT_EQ(bytes.at(0), std::byte{41});
    EXPECT_EQ(bytes.at(1), std::byte{0});
    EXPECT_EQ(bytes.at(4), std::byte{4});
}

TEST(InputPacketTest, NoEventIsLargerThanTheBudgetAssumes) {
    const std::vector<InputEvent> events{
        KeyEvent{.scan_code = 1, .extended = true, .pressed = true},
        MouseMove{.x = 1, .y = 1},
        MouseButtonEvent{.button = MouseButton::X1, .pressed = true},
        MouseWheel{.delta = 1, .horizontal = true},
    };
    for (const InputEvent& event : events) {
        ByteWriter writer;
        encode_input_event(writer, event);
        EXPECT_LE(writer.size(), k_max_input_event_size);
    }
}

TEST(InputPacketTest, FullPacketOfLargestEventsFitsTheBudget) {
    InputPacket packet{.first_sequence = 0, .events = {}};
    for (std::size_t index = 0; index < k_max_input_events; ++index) {
        packet.events.emplace_back(MouseMove{.x = 1, .y = 2});
    }
    const auto bytes = encode_input_packet(packet);
    EXPECT_EQ(
        bytes.size(), k_input_packet_header_size + (k_max_input_events * k_max_input_event_size)
    );
    EXPECT_EQ(decode_input_packet(bytes), packet);
}

TEST(InputPacketTest, RejectsEmptyAndOversizedCounts) {
    auto bytes = encode_input_packet(sample_packet());
    bytes.at(4) = std::byte{0};
    EXPECT_FALSE(decode_input_packet(bytes).has_value());
    bytes.at(4) = static_cast<std::byte>(k_max_input_events + 1);
    EXPECT_FALSE(decode_input_packet(bytes).has_value());
}

TEST(InputPacketTest, RejectsTruncationAndTrailingBytes) {
    const auto bytes = encode_input_packet(sample_packet());
    for (std::size_t size = 0; size < bytes.size(); ++size) {
        EXPECT_FALSE(decode_input_packet(std::span{bytes}.first(size)).has_value()) << size;
    }
    auto longer = bytes;
    longer.push_back(std::byte{0});
    EXPECT_FALSE(decode_input_packet(longer).has_value());
}

TEST(InputPacketTest, RejectsCountsThatTheEventsDoNotMatch) {
    auto bytes = encode_input_packet(sample_packet());
    bytes.at(4) = std::byte{3}; // one event left over
    EXPECT_FALSE(decode_input_packet(bytes).has_value());
    bytes.at(4) = std::byte{5}; // one event missing
    EXPECT_FALSE(decode_input_packet(bytes).has_value());
}

TEST(InputPacketTest, RejectsSequenceNumbersThatWouldWrap) {
    constexpr auto k_last = std::numeric_limits<std::uint32_t>::max();
    InputPacket packet = sample_packet();
    packet.first_sequence = k_last - 3; // four events: k_last-3 .. k_last
    EXPECT_TRUE(decode_input_packet(encode_input_packet(packet)).has_value());
    packet.first_sequence = k_last - 2; // the fourth would wrap to 0
    EXPECT_FALSE(decode_input_packet(encode_input_packet(packet)).has_value());
}

TEST(InputPacketTest, AckRoundTripsAndRejectsWrongSizes) {
    const InputAck ack{.next_sequence = 0xA1B2C3D4};
    const auto bytes = encode_input_ack(ack);
    ASSERT_EQ(bytes.size(), 4U);
    EXPECT_EQ(decode_input_ack(bytes), ack);
    EXPECT_FALSE(decode_input_ack(std::span{bytes}.first(3)).has_value());
    auto longer = bytes;
    longer.push_back(std::byte{0});
    EXPECT_FALSE(decode_input_ack(longer).has_value());
}

} // namespace
} // namespace viewport::protocol

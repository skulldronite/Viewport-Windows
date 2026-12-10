#include "protocol/audio_packet.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "protocol/constants.hpp"

namespace viewport::protocol {
namespace {

[[nodiscard]] std::vector<std::byte> filled(std::size_t size, std::uint8_t value) {
    return std::vector<std::byte>(size, static_cast<std::byte>(value));
}

[[nodiscard]] bool same_bytes(std::span<const std::byte> a, std::span<const std::byte> b) {
    return std::ranges::equal(a, b);
}

TEST(AudioPacketTest, RoundTripsWithAndWithoutThePreviousFrame) {
    const auto frame = filled(320, 0xAB);
    const auto previous = filled(318, 0xCD);
    for (const bool with_previous : {true, false}) {
        const AudioPacket packet{
            .sequence = 77,
            .burst = 3,
            .capture_time_us = 123'456'789,
            .frame = frame,
            .previous =
                with_previous ? std::span<const std::byte>{previous} : std::span<const std::byte>{},
        };
        const auto encoded = encode_audio_packet(packet);
        EXPECT_EQ(
            encoded.size(), k_audio_packet_header_size + frame.size() + packet.previous.size()
        );
        const auto decoded = decode_audio_packet(encoded);
        ASSERT_TRUE(decoded.has_value());
        EXPECT_EQ(decoded->sequence, 77U);
        EXPECT_EQ(decoded->burst, 3U);
        EXPECT_EQ(decoded->capture_time_us, 123'456'789U);
        EXPECT_TRUE(same_bytes(decoded->frame, frame));
        EXPECT_TRUE(same_bytes(decoded->previous, packet.previous));
    }
}

TEST(AudioPacketTest, WireLayoutIsStable) {
    const auto frame = filled(2, 0xEE);
    const auto previous = filled(1, 0xDD);
    const auto encoded = encode_audio_packet(
        AudioPacket{
            .sequence = 0x0102'0304,
            .burst = 0x05,
            .capture_time_us = 0x0607,
            .frame = frame,
            .previous = previous,
        }
    );
    const std::vector<std::uint8_t> expected{
        0x04,
        0x03,
        0x02,
        0x01, // sequence
        0x05, // burst
        0x07,
        0x06,
        0x00,
        0x00,
        0x00,
        0x00,
        0x00,
        0x00, // capture time
        0x02,
        0x00, // frame size
        0xEE,
        0xEE, // frame
        0xDD, // previous frame
    };
    ASSERT_EQ(encoded.size(), expected.size());
    for (std::size_t index = 0; index < expected.size(); ++index) {
        EXPECT_EQ(std::to_integer<std::uint8_t>(encoded.at(index)), expected.at(index)) << index;
    }
}

TEST(AudioPacketTest, RejectsMalformedPackets) {
    const auto frame = filled(10, 0x11);
    auto encoded = encode_audio_packet(AudioPacket{.sequence = 1, .frame = frame});

    // Truncated inside the header and inside the frame.
    EXPECT_FALSE(decode_audio_packet(std::span{encoded}.first(10)).has_value());
    EXPECT_FALSE(decode_audio_packet(std::span{encoded}.first(encoded.size() - 1)).has_value());

    // A zero or oversized frame length.
    auto empty = encoded;
    empty.at(13) = std::byte{0};
    empty.at(14) = std::byte{0};
    EXPECT_FALSE(decode_audio_packet(empty).has_value());
    auto huge = encoded;
    huge.at(13) = std::byte{0xFF};
    huge.at(14) = std::byte{0xFF};
    EXPECT_FALSE(decode_audio_packet(huge).has_value());

    // A previous frame larger than any real one.
    encoded.resize(encoded.size() + k_max_audio_frame_size + 1);
    EXPECT_FALSE(decode_audio_packet(encoded).has_value());
}

} // namespace
} // namespace viewport::protocol

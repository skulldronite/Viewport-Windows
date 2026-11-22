#include "protocol/video_packet.hpp"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

#include "common/byte_io.hpp"
#include "protocol/constants.hpp"

namespace viewport::protocol {
namespace {

[[nodiscard]] VideoPacketHeader valid_header() {
    return VideoPacketHeader{
        .frame_number = 0xFFFF'FFFF,
        .packet_index = 2,
        .packet_count = 3,
        .frame_size = 3000,
        .capture_time_us = 0x0123'4567'89AB'CDEF,
        .encode_duration_us = 4200,
        .keyframe = true,
    };
}

[[nodiscard]] std::vector<std::byte> encode(const VideoPacketHeader& header) {
    ByteWriter writer;
    encode_video_packet_header(writer, header);
    return std::move(writer).take();
}

[[nodiscard]] std::optional<VideoPacketHeader> decode(const std::vector<std::byte>& bytes) {
    ByteReader reader{bytes};
    return decode_video_packet_header(reader);
}

TEST(VideoPacketTest, RoundTripsAndHasTheDocumentedSize) {
    const auto encoded = encode(valid_header());
    EXPECT_EQ(encoded.size(), k_video_packet_header_size);
    const auto decoded = decode(encoded);
    ASSERT_TRUE(decoded.has_value());
    EXPECT_EQ(*decoded, valid_header());
}

TEST(VideoPacketTest, LeavesThePayloadUnread) {
    auto bytes = encode(valid_header());
    bytes.push_back(std::byte{0xAA});
    ByteReader reader{bytes};
    ASSERT_TRUE(decode_video_packet_header(reader).has_value());
    EXPECT_EQ(reader.remaining(), 1U);
}

TEST(VideoPacketTest, KeyframeFlagIsTheLastByte) {
    auto header = valid_header();
    header.keyframe = false;
    EXPECT_EQ(encode(header).back(), std::byte{0x00});
    EXPECT_EQ(encode(valid_header()).back(), std::byte{0x01});
}

TEST(VideoPacketTest, RejectsTruncatedHeader) {
    auto bytes = encode(valid_header());
    bytes.pop_back();
    EXPECT_FALSE(decode(bytes).has_value());
}

TEST(VideoPacketTest, RejectsInconsistentPacketNumbering) {
    auto zero_count = valid_header();
    zero_count.packet_count = 0;
    zero_count.packet_index = 0;
    EXPECT_FALSE(decode(encode(zero_count)).has_value());

    auto index_past_end = valid_header();
    index_past_end.packet_index = index_past_end.packet_count;
    EXPECT_FALSE(decode(encode(index_past_end)).has_value());

    auto too_many = valid_header();
    too_many.packet_count = k_max_packets_per_frame + 1;
    EXPECT_FALSE(decode(encode(too_many)).has_value());
}

TEST(VideoPacketTest, RejectsImplausibleFrameSizes) {
    auto fewer_bytes_than_packets = valid_header();
    fewer_bytes_than_packets.frame_size = 2;
    EXPECT_FALSE(decode(encode(fewer_bytes_than_packets)).has_value());

    auto more_than_packets_can_hold = valid_header();
    more_than_packets_can_hold.frame_size = 3 * k_max_datagram_size + 1;
    EXPECT_FALSE(decode(encode(more_than_packets_can_hold)).has_value());

    auto oversized = valid_header();
    oversized.packet_count = k_max_packets_per_frame;
    oversized.frame_size = k_max_frame_size + 1;
    EXPECT_FALSE(decode(encode(oversized)).has_value());
}

TEST(VideoPacketTest, RejectsUnknownFlagBits) {
    auto bytes = encode(valid_header());
    bytes.back() = std::byte{0x03};
    EXPECT_FALSE(decode(bytes).has_value());
}

} // namespace
} // namespace viewport::protocol

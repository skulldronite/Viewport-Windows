#include "protocol/video_packet.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>

#include "common/byte_io.hpp"
#include "protocol/constants.hpp"

namespace viewport::protocol {

namespace {

constexpr std::uint8_t k_keyframe_bit = 1U << 0U;
constexpr std::uint8_t k_known_flag_bits = k_keyframe_bit;

/// Every packet carries at least one byte and at most one datagram's worth of the frame.
[[nodiscard]] constexpr bool
plausible_frame_size(std::uint32_t frame_size, std::uint16_t packet_count) noexcept {
    const auto max_for_packets = static_cast<std::uint64_t>(packet_count) * k_max_datagram_size;
    return frame_size >= packet_count && frame_size <= k_max_frame_size
           && frame_size <= max_for_packets;
}

} // namespace

void encode_video_packet_header(ByteWriter& writer, const VideoPacketHeader& header) {
    writer.write(header.frame_number);
    writer.write(header.packet_index);
    writer.write(header.packet_count);
    writer.write(header.frame_size);
    writer.write(header.capture_time_us);
    writer.write(header.encode_duration_us);
    writer.write(header.keyframe ? k_keyframe_bit : std::uint8_t{0});
}

std::optional<VideoPacketHeader> decode_video_packet_header(ByteReader& reader) {
    const auto frame_number = reader.read<std::uint32_t>();
    const auto packet_index = reader.read<std::uint16_t>();
    const auto packet_count = reader.read<std::uint16_t>();
    const auto frame_size = reader.read<std::uint32_t>();
    const auto capture_time = reader.read<std::uint64_t>();
    const auto encode_duration = reader.read<std::uint32_t>();
    const auto flags = reader.read<std::uint8_t>();
    if (!frame_number || !packet_index || !packet_count || !frame_size || !capture_time
        || !encode_duration || !flags) {
        return std::nullopt;
    }

    const bool valid_count = *packet_count >= 1 && *packet_count <= k_max_packets_per_frame;
    const bool valid_index = *packet_index < *packet_count;
    const bool only_known_flags = (*flags | k_known_flag_bits) == k_known_flag_bits;
    if (!valid_count || !valid_index || !only_known_flags
        || !plausible_frame_size(*frame_size, *packet_count)) {
        return std::nullopt;
    }

    return VideoPacketHeader{
        .frame_number = *frame_number,
        .packet_index = *packet_index,
        .packet_count = *packet_count,
        .frame_size = *frame_size,
        .capture_time_us = *capture_time,
        .encode_duration_us = *encode_duration,
        .keyframe = (*flags & k_keyframe_bit) != 0,
    };
}

} // namespace viewport::protocol

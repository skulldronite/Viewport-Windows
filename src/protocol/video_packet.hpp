// Header at the start of every UDP video packet (host -> client).
//
// An encoded frame is split into packet_count packets numbered 0..packet_count-1. Each packet
// repeats the frame's metadata, so the client can start reassembling from whichever packet
// arrives first.

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>

#include "common/byte_io.hpp"

namespace viewport::protocol {

struct VideoPacketHeader {
    std::uint32_t frame_number = 0;       ///< +1 per encoded frame; wraps around.
    std::uint16_t packet_index = 0;       ///< Position of this packet within the frame.
    std::uint16_t packet_count = 0;       ///< Packets in the frame (>= 1).
    std::uint32_t frame_size = 0;         ///< Total encoded bytes in the frame.
    std::uint64_t capture_time_us = 0;    ///< Host monotonic clock when the frame was captured.
    std::uint32_t encode_duration_us = 0; ///< Time the host spent converting and encoding.
    bool keyframe = false;                ///< IDR frame: decodable without earlier frames.

    bool operator==(const VideoPacketHeader&) const = default;
};

/// Encoded size of VideoPacketHeader.
inline constexpr std::size_t k_video_packet_header_size = 25;

/// Appends the header. It must be valid (as decode_video_packet_header would accept).
void encode_video_packet_header(ByteWriter& writer, const VideoPacketHeader& header);

/// Reads and validates a header; std::nullopt for anything malformed or inconsistent.
[[nodiscard]] std::optional<VideoPacketHeader> decode_video_packet_header(ByteReader& reader);

} // namespace viewport::protocol

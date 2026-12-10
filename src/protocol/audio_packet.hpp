// Payload of an Audio datagram (host -> client): one 10 ms Opus frame of the PC's sound, plus
// a copy of the frame before it.
//
// Layout: u32 sequence, u8 burst, u64 capture time, u16 frame size, the frame, then the previous
// frame (whatever bytes remain; none for the first frame of a burst).
//
// The host sends nothing while the PC is silent. Each stretch of sound is a "burst" with its own
// number, so the client can tell a new burst from a long loss. The copy of the previous frame
// lets the client replace a lost datagram with the next one (Opus' own in-band FEC does not
// work in the low-delay mode used here).

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace viewport::protocol {

struct AudioPacket {
    std::uint32_t sequence = 0;          ///< +1 per frame within a burst; wraps around.
    std::uint8_t burst = 0;              ///< +1 each time sound resumes after silence; wraps.
    std::uint64_t capture_time_us = 0;   ///< Host monotonic clock when the frame was captured.
    std::span<const std::byte> frame;    ///< Opus frame `sequence`.
    std::span<const std::byte> previous; ///< Opus frame `sequence - 1`, or empty.
};

/// Bytes before the frame.
inline constexpr std::size_t k_audio_packet_header_size = 15;

/// Serialises a packet. Both frames must be at most k_max_audio_frame_size bytes and `frame`
/// must not be empty.
[[nodiscard]] std::vector<std::byte> encode_audio_packet(const AudioPacket& packet);

/// Parses a packet whose frames borrow from `payload`; std::nullopt if malformed.
[[nodiscard]] std::optional<AudioPacket> decode_audio_packet(std::span<const std::byte> payload);

} // namespace viewport::protocol

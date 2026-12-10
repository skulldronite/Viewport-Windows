// Types and sizes of the encrypted UDP datagrams.
//
// Every datagram is sealed by crypto::DatagramSealer, whose clear-text (but authenticated) type
// byte is one of DatagramType. Payload layouts:
//   Hello    client -> host  empty; tells the host where to send video, repeated as keepalive
//   Video    host -> client  VideoPacketHeader + one slice of an encoded frame
//   Input    client -> host  input events (Phase 6)
//   InputAck host -> client  acknowledgement of input events (Phase 6)
//   Audio    host -> client  one Opus frame of the PC's sound (protocol/audio_packet.hpp)

#pragma once

#include <cstddef>
#include <cstdint>

#include "protocol/constants.hpp"
#include "protocol/video_packet.hpp"

namespace viewport::protocol {

enum class DatagramType : std::uint8_t {
    Hello = 1,
    Video = 2,
    Input = 3,
    InputAck = 4,
    Audio = 5,
};

/// Bytes the encryption layer adds to every datagram: u8 type + u64 counter + 16-byte tag.
/// Must equal crypto::k_datagram_overhead (checked where both are visible).
inline constexpr std::size_t k_datagram_encryption_overhead = 1 + 8 + 16;

/// Encoded-frame bytes carried by one video datagram.
inline constexpr std::size_t k_max_video_payload =
    k_max_datagram_size - k_datagram_encryption_overhead - k_video_packet_header_size;

// NOLINTNEXTLINE(readability-magic-numbers): documents the resulting per-packet budget.
static_assert(k_max_video_payload == 1350);

} // namespace viewport::protocol

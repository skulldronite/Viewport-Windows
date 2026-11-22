// Wire-protocol constants shared by host and client.
//
// Changing any value here is a protocol change: bump k_protocol_version with it.

#pragma once

#include <cstddef>
#include <cstdint>

namespace viewport::protocol {

/// Host and client must report exactly the same version to talk to each other.
inline constexpr std::uint16_t k_protocol_version = 3;

/// The bytes 'V' 'P' 'R' 'T' read as a little-endian u32; opens every handshake.
inline constexpr std::uint32_t k_magic = 0x5452'5056;

/// The host listens on this port for TCP (control) and UDP (video and input).
inline constexpr std::uint16_t k_default_port = 45710;

/// Upper bound for one control message (type + payload), before encryption.
inline constexpr std::size_t k_max_control_message_size = std::size_t{64} * 1024U;

/// Upper bound for one UDP datagram. Ethernet/IPv4 allows 1472 bytes of UDP payload; staying
/// well below that means datagrams are never fragmented, even over VPNs or PPPoE.
inline constexpr std::size_t k_max_datagram_size = 1400;

// Stream parameters accepted from the peer.
inline constexpr std::uint16_t k_min_stream_dimension = 64;
inline constexpr std::uint16_t k_max_stream_dimension = 8192;
inline constexpr std::uint8_t k_min_frame_rate = 1;
inline constexpr std::uint8_t k_max_frame_rate = 240;
inline constexpr std::uint32_t k_min_bitrate_kbps = 500;
inline constexpr std::uint32_t k_max_bitrate_kbps = 200'000;
/// StreamRequest bitrate meaning "let the host choose one for this resolution and codec".
inline constexpr std::uint32_t k_automatic_bitrate = 0;

// Encoded video frames.
inline constexpr std::uint32_t k_max_frame_size = 8U * 1024U * 1024U;
inline constexpr std::uint16_t k_max_packets_per_frame = 8192;

} // namespace viewport::protocol

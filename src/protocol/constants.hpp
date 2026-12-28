// Wire-protocol constants shared by host and client.
//
// Changing any value here is a protocol change: bump k_protocol_version with it.

#pragma once

#include <cstddef>
#include <cstdint>

namespace viewport::protocol {

/// Host and client must report exactly the same version to talk to each other.
inline constexpr std::uint16_t k_protocol_version = 15;

/// The bytes 'V' 'P' 'R' 'T' read as a little-endian u32; opens every handshake.
inline constexpr std::uint32_t k_magic = 0x5452'5056;

/// The host listens on this port for TCP (control) and UDP (video and input).
inline constexpr std::uint16_t k_default_port = 45710;

/// Upper bound for one control message (type + payload), before encryption.
inline constexpr std::size_t k_max_control_message_size = std::size_t{64} * 1024U;

/// Upper bound for one message on any encrypted TCP stream. The control connection accepts only
/// k_max_control_message_size; the bulk connection (bulk_messages.hpp) needs more.
inline constexpr std::size_t k_max_stream_message_size = std::size_t{4} * 1024U * 1024U;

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
// Display zoom a client may ask for, in percent.
inline constexpr std::uint16_t k_min_display_scale = 100;
inline constexpr std::uint16_t k_max_display_scale = 500;

// How hard the PC's encoder works on each frame: 1 = fastest, 7 = best picture.
inline constexpr std::uint8_t k_min_encoder_effort = 1;
inline constexpr std::uint8_t k_max_encoder_effort = 7;
inline constexpr std::uint8_t k_default_encoder_effort = 4;

// Audio (the PC's sound): Opus, always this format. A frame is 10 ms of sound.
inline constexpr std::uint32_t k_audio_sample_rate = 48'000;
inline constexpr std::uint16_t k_audio_channels = 2;
inline constexpr std::uint16_t k_audio_frame_samples = 480; ///< Per channel, per frame.
inline constexpr std::uint32_t k_audio_bitrate_bps = 256'000;
/// Largest encoded audio frame accepted (a 10 ms frame at 256 kbps is 320 bytes).
inline constexpr std::uint16_t k_max_audio_frame_size = 600;

// The shared clipboard (protocol/clipboard_chunk.hpp): one item at a time, compressed and sent
// in pieces small enough not to hold up the other control messages.
inline constexpr std::size_t k_max_clipboard_chunk_size = std::size_t{32} * 1024U;
inline constexpr std::uint32_t k_max_clipboard_text_size = 8U * 1024U * 1024U; ///< UTF-8 bytes.
inline constexpr std::uint16_t k_max_clipboard_image_dimension = 16'384;
/// 64 million (2^26) pixels, such as 8192 x 8192 or 16384 x 4096.
inline constexpr std::uint32_t k_max_clipboard_image_pixels = 64U * 1024U * 1024U;
inline constexpr std::uint32_t k_clipboard_bytes_per_pixel = 4;
/// Compressing something incompressible can make it slightly larger.
inline constexpr std::uint32_t k_max_clipboard_packed_size =
    (k_max_clipboard_image_pixels * k_clipboard_bytes_per_pixel) + (1U << 20U);

// Encoded video frames.
inline constexpr std::uint32_t k_max_frame_size = 8U * 1024U * 1024U;
inline constexpr std::uint16_t k_max_packets_per_frame = 8192;

} // namespace viewport::protocol

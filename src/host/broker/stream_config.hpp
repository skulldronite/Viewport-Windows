// Decides the stream the host sends for a client's request.

#pragma once

#include <cstdint>

#include "protocol/control_messages.hpp"

namespace viewport::host {

/// The host never sends more frames per second than this, whatever its monitor's refresh rate.
inline constexpr std::uint8_t k_max_stream_frame_rate = 60;

/// Size of the captured desktop in pixels.
struct SourceSize {
    std::uint16_t width = 0;
    std::uint16_t height = 0;
};

/// - Codec: the client's explicit choice, otherwise HEVC when it can decode it, else H.264.
/// - Size: the source scaled down (never up) to fit the requested size, aspect ratio kept, with
///   even dimensions as NV12 requires.
/// - Frame rate: the request, capped at k_max_stream_frame_rate. Bitrate: the request.
[[nodiscard]] protocol::StreamStarted
choose_stream(const protocol::StreamRequest& request, SourceSize source) noexcept;

} // namespace viewport::host

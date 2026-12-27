// Decides the stream the host sends for a client's request.

#pragma once

#include <cstdint>
#include <optional>

#include "protocol/control_messages.hpp"

namespace viewport::host {

/// The host never sends more frames per second than this, whatever its monitor's refresh rate.
inline constexpr std::uint8_t k_max_stream_frame_rate = 60;

/// The automatic bitrate is fixed for the session (it never adapts, so quality never wobbles)
/// and scales with the pixels sent per second. HEVC gets 0.24 bits per pixel per frame: 1080p
/// at 60 fps is about 30 Mbps. H.264 needs about 1.4 times the bits of HEVC for the same
/// sharpness, so it gets 0.34: a 1600 x 900 Intel host at 60 fps sends about 29 Mbps. (H.264 is
/// chosen for any client when the host's chip has no HEVC encoder, so it must not be starved
/// to suit weak Wi-Fi; a laptop on such a link can ask for a fixed lower bitrate instead.) Both
/// are clamped to a sensible range.
inline constexpr std::uint32_t k_hevc_millibits_per_pixel = 240;
inline constexpr std::uint32_t k_h264_millibits_per_pixel = 340;
inline constexpr std::uint32_t k_min_automatic_bitrate_kbps = 5'000;
inline constexpr std::uint32_t k_max_automatic_bitrate_kbps = 50'000;

/// Size of the captured desktop in pixels.
struct SourceSize {
    std::uint16_t width = 0;
    std::uint16_t height = 0;
};

/// The codecs the host's encoder can produce.
struct EncoderSupport {
    bool h264 = false;
    bool hevc = false;

    [[nodiscard]] constexpr bool any() const noexcept { return h264 || hevc; }
    [[nodiscard]] constexpr bool supports(protocol::Codec codec) const noexcept {
        return codec == protocol::Codec::Hevc ? hevc : h264;
    }
    bool operator==(const EncoderSupport&) const = default;
};

/// A codec both sides support: the client's explicit choice if the encoder has it, otherwise
/// HEVC, otherwise H.264. std::nullopt if they have none in common.
[[nodiscard]] std::optional<protocol::Codec>
choose_codec(const protocol::StreamRequest& request, EncoderSupport encoder) noexcept;

/// - Codec: `codec` (from choose_codec).
/// - Size: the source scaled down (never up) to fit the requested size, aspect ratio kept, with
///   even dimensions as NV12 requires.
/// - Full colour: as asked, unless the taller coded frame would be too tall to decode.
/// - Frame rate: the request, capped at k_max_stream_frame_rate.
/// - Bitrate: the request's fixed choice, or automatic_bitrate_kbps() for the chosen stream.
[[nodiscard]] protocol::StreamStarted choose_stream(
    const protocol::StreamRequest& request, SourceSize source, protocol::Codec codec
) noexcept;

/// The automatic bitrate for a stream (see k_hevc_millibits_per_pixel), half as much again in
/// full colour, rounded down to a multiple of 100 kbps.
[[nodiscard]] std::uint32_t automatic_bitrate_kbps(
    protocol::Codec codec,
    std::uint16_t width,
    std::uint16_t height,
    std::uint8_t frame_rate,
    bool full_colour = false
) noexcept;

} // namespace viewport::host

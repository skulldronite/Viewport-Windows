#include "host/broker/stream_config.hpp"

#include <algorithm>
#include <cstdint>
#include <optional>

#include "protocol/constants.hpp"
#include "protocol/control_messages.hpp"
#include "protocol/full_colour.hpp"

namespace viewport::host {

namespace {

/// Rounds down to an even value, but never below the protocol minimum.
[[nodiscard]] std::uint16_t even_dimension(std::uint32_t value) noexcept {
    const std::uint32_t even = value & ~std::uint32_t{1};
    return static_cast<std::uint16_t>(
        std::max<std::uint32_t>(even, protocol::k_min_stream_dimension)
    );
}

} // namespace

std::optional<protocol::Codec>
choose_codec(const protocol::StreamRequest& request, EncoderSupport encoder) noexcept {
    const bool hevc = request.decodes_hevc && encoder.hevc;
    const bool h264 = request.decodes_h264 && encoder.h264;
    if (request.preference == protocol::CodecPreference::Hevc && hevc) {
        return protocol::Codec::Hevc;
    }
    if (request.preference == protocol::CodecPreference::H264 && h264) {
        return protocol::Codec::H264;
    }
    if (hevc) {
        return protocol::Codec::Hevc;
    }
    if (h264) {
        return protocol::Codec::H264;
    }
    return std::nullopt;
}

protocol::StreamStarted choose_stream(
    const protocol::StreamRequest& request, SourceSize source, protocol::Codec codec
) noexcept {
    const std::uint32_t source_width = std::max<std::uint32_t>(source.width, 1);
    const std::uint32_t source_height = std::max<std::uint32_t>(source.height, 1);

    // Integer arithmetic: compare aspect ratios by cross-multiplying, so there is no rounding
    // drift. The limiting side gets min(source, requested); the other follows proportionally.
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    if (source_width * request.height >= source_height * request.width) {
        width = std::min<std::uint32_t>(source_width, request.width);
        height = source_height * width / source_width;
    } else {
        height = std::min<std::uint32_t>(source_height, request.height);
        width = source_width * height / source_height;
    }

    protocol::StreamStarted stream{
        .codec = codec,
        .width = even_dimension(width),
        .height = even_dimension(height),
        .frame_rate = std::min(request.frame_rate, k_max_stream_frame_rate),
        .bitrate_kbps = request.bitrate_kbps,
    };
    stream.full_colour = request.full_colour
                         && protocol::full_colour_coded_height(stream.height)
                                <= protocol::k_max_full_colour_coded_height;
    if (stream.bitrate_kbps == protocol::k_automatic_bitrate) {
        stream.bitrate_kbps = automatic_bitrate_kbps(
            stream.codec, stream.width, stream.height, stream.frame_rate, stream.full_colour
        );
    }
    return stream;
}

std::uint32_t automatic_bitrate_kbps(
    protocol::Codec codec,
    std::uint16_t width,
    std::uint16_t height,
    std::uint8_t frame_rate,
    bool full_colour
) noexcept {
    constexpr std::uint64_t k_millibits_per_kilobit = 1'000'000;
    constexpr std::uint64_t k_step_kbps = 100;
    const std::uint64_t millibits_per_pixel =
        codec == protocol::Codec::Hevc ? k_hevc_millibits_per_pixel : k_h264_millibits_per_pixel;
    const std::uint64_t pixels_per_second = std::uint64_t{width} * height * frame_rate;
    std::uint64_t kbps = pixels_per_second * millibits_per_pixel / k_millibits_per_kilobit;
    if (full_colour) {
        kbps += kbps / 2; // half as many samples again: 4:4:4 against 4:2:0
    }
    const std::uint64_t clamped = std::clamp<std::uint64_t>(
        kbps / k_step_kbps * k_step_kbps, k_min_automatic_bitrate_kbps, k_max_automatic_bitrate_kbps
    );
    return static_cast<std::uint32_t>(clamped);
}

} // namespace viewport::host

#include "host/broker/stream_config.hpp"

#include <algorithm>
#include <cstdint>

#include "protocol/constants.hpp"
#include "protocol/control_messages.hpp"

namespace viewport::host {

namespace {

[[nodiscard]] protocol::Codec choose_codec(const protocol::StreamRequest& request) noexcept {
    switch (request.preference) {
        case protocol::CodecPreference::H264:
            return protocol::Codec::H264;
        case protocol::CodecPreference::Hevc:
            return protocol::Codec::Hevc;
        case protocol::CodecPreference::Automatic:
            break;
    }
    return request.decodes_hevc ? protocol::Codec::Hevc : protocol::Codec::H264;
}

/// Rounds down to an even value, but never below the protocol minimum.
[[nodiscard]] std::uint16_t even_dimension(std::uint32_t value) noexcept {
    const std::uint32_t even = value & ~std::uint32_t{1};
    return static_cast<std::uint16_t>(
        std::max<std::uint32_t>(even, protocol::k_min_stream_dimension)
    );
}

} // namespace

protocol::StreamStarted
choose_stream(const protocol::StreamRequest& request, SourceSize source) noexcept {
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

    return protocol::StreamStarted{
        .codec = choose_codec(request),
        .width = even_dimension(width),
        .height = even_dimension(height),
        .frame_rate = std::min(request.frame_rate, k_max_stream_frame_rate),
        .bitrate_kbps = request.bitrate_kbps,
    };
}

} // namespace viewport::host

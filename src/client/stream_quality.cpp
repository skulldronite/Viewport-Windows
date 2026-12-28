#include "client/stream_quality.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>
#include <system_error>
#include <utility>

#include "protocol/constants.hpp"
#include "protocol/control_messages.hpp"

namespace viewport::client {

namespace {

constexpr std::array<std::pair<PictureSize, std::string_view>, 4> k_size_names{
    {
        {PictureSize::MatchScreen, "screen"},
        {PictureSize::Full, "full"},
        {PictureSize::Up1080p, "1080p"},
        {PictureSize::Up720p, "720p"},
    },
};

constexpr PixelSize k_1080p{.width = 1920, .height = 1080};
constexpr PixelSize k_720p{.width = 1280, .height = 720};
/// Larger than any screen, so the host sends its own resolution.
constexpr PixelSize k_unlimited{
    .width = protocol::k_max_stream_dimension,
    .height = protocol::k_max_stream_dimension,
};

[[nodiscard]] PixelSize box_for(PictureSize size, PixelSize screen) noexcept {
    switch (size) {
        case PictureSize::Full:
            return k_unlimited;
        case PictureSize::Up1080p:
            return k_1080p;
        case PictureSize::Up720p:
            return k_720p;
        case PictureSize::MatchScreen:
            break;
    }
    return screen;
}

} // namespace

std::string_view picture_size_name(PictureSize size) noexcept {
    const auto found =
        std::ranges::find(k_size_names, size, [](const auto& entry) { return entry.first; });
    return found == k_size_names.end() ? k_size_names.front().second : found->second;
}

std::optional<PictureSize> parse_picture_size(std::string_view name) noexcept {
    const auto found =
        std::ranges::find(k_size_names, name, [](const auto& entry) { return entry.second; });
    return found == k_size_names.end() ? std::nullopt : std::optional{found->first};
}

std::optional<std::uint32_t> parse_bitrate_mbps(std::string_view text) noexcept {
    std::uint32_t value = 0;
    const char* const end = std::to_address(text.end());
    const auto [stopped, error] = std::from_chars(std::to_address(text.begin()), end, value);
    if (error != std::errc{} || stopped != end
        || std::ranges::find(k_bitrate_choices_mbps, value) == k_bitrate_choices_mbps.end()) {
        return std::nullopt;
    }
    return value;
}

std::optional<std::uint8_t> parse_encoder_effort(std::string_view text) noexcept {
    std::uint8_t value = 0;
    const char* const end = std::to_address(text.end());
    const auto [stopped, error] = std::from_chars(std::to_address(text.begin()), end, value);
    if (error != std::errc{} || stopped != end || value < protocol::k_min_encoder_effort
        || value > protocol::k_max_encoder_effort) {
        return std::nullopt;
    }
    return value;
}

void apply_quality(
    protocol::StreamRequest& request,
    const StreamQuality& quality,
    PixelSize screen,
    std::uint16_t scale_percent
) noexcept {
    constexpr std::uint32_t k_kbps_per_mbps = 1000;
    const PixelSize box = quality.match_display ? screen : box_for(quality.picture_size, screen);
    request.preference = quality.h264_only && request.decodes_h264
                             ? protocol::CodecPreference::H264
                             : protocol::CodecPreference::Automatic;
    request.width = box.width;
    request.height = box.height;
    request.full_colour = quality.full_colour;
    request.encoder_effort = quality.encoder_effort;
    request.display_scale_percent =
        quality.match_display
            ? std::clamp(
                  scale_percent, protocol::k_min_display_scale, protocol::k_max_display_scale
              )
            : std::uint16_t{0};
    request.bitrate_kbps = quality.bitrate_mbps == 0 ? protocol::k_automatic_bitrate
                                                     : quality.bitrate_mbps * k_kbps_per_mbps;
}

} // namespace viewport::client

// The user's choice of picture size and bitrate, and what it asks the host for.
//
// The host never enlarges its screen and keeps the screen's shape, so a size here is a box the
// picture must fit in.

#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>

#include "protocol/constants.hpp"
#include "protocol/control_messages.hpp"

namespace viewport::client {

enum class PictureSize : std::uint8_t {
    MatchScreen, ///< This computer's screen: nothing is sent that it cannot show.
    Full,        ///< The PC's own resolution, shrunk here (sharper, more work for both).
    Up1080p,
    Up720p,
};

/// The bitrates offered, in Mbit/s; 0 lets the host choose for the stream.
inline constexpr std::array<std::uint32_t, 6> k_bitrate_choices_mbps{0, 10, 20, 35, 50, 80};

struct StreamQuality {
    PictureSize picture_size = PictureSize::MatchScreen;
    std::uint32_t bitrate_mbps = 0; ///< One of k_bitrate_choices_mbps.
    /// Ask the PC to take on this computer's resolution and zoom; overrides picture_size.
    bool match_display = false;
    /// Ask for every chroma sample, so coloured text stays sharp.
    bool full_colour = false;
    /// The PC's encoder: 1 = fastest, 7 = best picture.
    std::uint8_t encoder_effort = protocol::k_default_encoder_effort;
    /// Ask for H.264 even where both ends can do H.265.
    bool h264_only = false;

    bool operator==(const StreamQuality&) const = default;
};

struct PixelSize {
    std::uint16_t width = 0;
    std::uint16_t height = 0;
};

/// The name of a picture size in the settings file.
[[nodiscard]] std::string_view picture_size_name(PictureSize size) noexcept;
[[nodiscard]] std::optional<PictureSize> parse_picture_size(std::string_view name) noexcept;

/// `text` as one of the offered bitrates.
[[nodiscard]] std::optional<std::uint32_t> parse_bitrate_mbps(std::string_view text) noexcept;

/// `text` as an encoder effort in range.
[[nodiscard]] std::optional<std::uint8_t> parse_encoder_effort(std::string_view text) noexcept;

/// Sets the request's codec preference, size, bitrate and screen matching from the user's choice.
/// `screen` and `scale_percent` (its zoom) are this computer's.
void apply_quality(
    protocol::StreamRequest& request,
    const StreamQuality& quality,
    PixelSize screen,
    std::uint16_t scale_percent = protocol::k_min_display_scale
) noexcept;

} // namespace viewport::client

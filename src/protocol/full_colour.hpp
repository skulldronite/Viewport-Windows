// Full colour: the layout of a picture that carries every chroma sample through 4:2:0 video.
//
// The coded frame is taller than the picture. Its top `height` rows are the ordinary NV12 picture;
// its luma is complete and its chroma holds the samples at even columns of even rows. From row
// colour_offset(height) down, a second block carries the other three quarters:
//   - luma plane: Cb of the odd columns in the left half, Cr of the odd columns in the right half,
//     one row per picture row;
//   - chroma plane: (Cb, Cr) of the even columns of the odd rows.
// Every sample is sent exactly once, so the receiver rebuilds 4:4:4.

#pragma once

#include <cstdint>

namespace viewport::protocol {

/// The second block starts on a macroblock boundary, so compressing one never smears into the
/// other.
inline constexpr std::uint32_t k_colour_alignment = 16;
/// The tallest coded frame offered in full colour (H.264 hardware decoders stop near here).
inline constexpr std::uint32_t k_max_full_colour_coded_height = 2304;

/// The coded row at which the second block starts.
[[nodiscard]] constexpr std::uint32_t colour_offset(std::uint32_t height) noexcept {
    return (height + k_colour_alignment - 1) / k_colour_alignment * k_colour_alignment;
}

/// The height of the coded frame for a full-colour picture of this height.
[[nodiscard]] constexpr std::uint32_t full_colour_coded_height(std::uint32_t height) noexcept {
    return colour_offset(height) + height;
}

} // namespace viewport::protocol

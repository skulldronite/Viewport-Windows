// Resizes the host's mouse pointer for this laptop's display scaling.
//
// Windows draws the pointer bigger on a scaled display (64 x 64 at 200 % instead of 32 x 32), and
// the host sends it as drawn. Shown unchanged on a laptop at 100 %, a 200 % host's pointer looks
// twice as big as the laptop's own. scale_cursor() redraws it for the laptop's scaling:
// - growing: every pixel is repeated (nearest neighbour), keeping edges crisp;
// - shrinking: a colour pointer with alpha averages each covered block (smooth edges); a
//   pointer that inverts the screen (no alpha) keeps one pixel per block, as its colour and mask
//   values cannot be blended.
// The hotspot moves with the image.

#pragma once

#include <cstdint>

#include "protocol/control_messages.hpp"

namespace viewport::client {

/// Largest side of a scaled pointer (a 96-pixel pointer from a 100 % host on a 300 % laptop).
inline constexpr std::uint16_t k_max_scaled_cursor = 288;

/// `shape` redrawn for a display at `target_dpi`; unchanged if that is already its scaling.
[[nodiscard]] protocol::CursorShape
scale_cursor(const protocol::CursorShape& shape, unsigned target_dpi);

} // namespace viewport::client

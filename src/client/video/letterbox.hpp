// Where the picture sits in the window: the largest rectangle with the picture's aspect ratio
// that fits, centred; with `enlarge` off, never bigger than the picture itself (a smaller
// screen is shown pixel for pixel, with black borders, instead of stretched and blurred).
// Shared by the renderer (to draw) and the input mapping (to aim the mouse), so the two can
// never disagree.

#pragma once

#include <numeric>

namespace viewport::client {

/// A rectangle in window client pixels (floating point: the fit is rarely whole pixels).
struct PictureRect {
    float left = 0.0F;
    float top = 0.0F;
    float width = 0.0F;
    float height = 0.0F;
};

[[nodiscard]] constexpr PictureRect fit_picture(
    float window_width,
    float window_height,
    float picture_width,
    float picture_height,
    bool enlarge = true
) noexcept {
    if (window_width <= 0.0F || window_height <= 0.0F || picture_width <= 0.0F
        || picture_height <= 0.0F) {
        return PictureRect{};
    }
    // The side that touches the window is set exactly, so no sub-pixel gap shows at its edges.
    const bool fits_width = window_width * picture_height <= window_height * picture_width;
    float width = fits_width ? window_width : picture_width * window_height / picture_height;
    float height = fits_width ? picture_height * window_width / picture_width : window_height;
    if (!enlarge && width > picture_width) {
        width = picture_width;
        height = picture_height;
    }
    return PictureRect{
        .left = std::midpoint(0.0F, window_width - width),
        .top = std::midpoint(0.0F, window_height - height),
        .width = width,
        .height = height,
    };
}

} // namespace viewport::client

// How a monitor's desktop is turned relative to the image Desktop Duplication delivers.
//
// Duplication hands out the image in the panel's own (scan-out) orientation. On a monitor that
// is turned, or on a device whose panel is mounted sideways (the Legion Go's 1600x2560 panel
// shows a 2560x1600 desktop), the image must be turned back before it is streamed. The mapping
// below follows Microsoft's Desktop Duplication sample: for a 90-degree desktop of width W, the
// image pixel (x, y) shows desktop pixel (W - y, x).

#pragma once

#include <dxgi.h>

#include <array>
#include <cstdint>

#include "host/broker/stream_config.hpp"

namespace viewport::host {

enum class Rotation : std::uint8_t {
    None,
    Rotate90,
    Rotate180,
    Rotate270,
};

[[nodiscard]] constexpr Rotation rotation_of(DXGI_MODE_ROTATION rotation) noexcept {
    switch (rotation) {
        case DXGI_MODE_ROTATION_ROTATE90:
            return Rotation::Rotate90;
        case DXGI_MODE_ROTATION_ROTATE180:
            return Rotation::Rotate180;
        case DXGI_MODE_ROTATION_ROTATE270:
            return Rotation::Rotate270;
        default:
            return Rotation::None;
    }
}

[[nodiscard]] constexpr bool swaps_axes(Rotation rotation) noexcept {
    return rotation == Rotation::Rotate90 || rotation == Rotation::Rotate270;
}

/// Degrees, for the log.
[[nodiscard]] constexpr int degrees(Rotation rotation) noexcept {
    constexpr int k_quarter = 90;
    return static_cast<int>(rotation) * k_quarter;
}

/// The image size Duplication delivers for a desktop of `desktop` size.
[[nodiscard]] constexpr SourceSize image_size(SourceSize desktop, Rotation rotation) noexcept {
    return swaps_axes(rotation) ? SourceSize{.width = desktop.height, .height = desktop.width}
                                : desktop;
}

/// The desktop size shown by an image of `image` size.
[[nodiscard]] constexpr SourceSize desktop_size(SourceSize image, Rotation rotation) noexcept {
    return image_size(image, rotation); // swapping is its own inverse
}

/// Where a desktop position (u, v in 0..1, top-left origin) lies in the image:
/// image_uv = origin + u * axis_u + v * axis_v.
struct UvMapping {
    std::array<float, 2> origin{};
    std::array<float, 2> axis_u{};
    std::array<float, 2> axis_v{};
};

[[nodiscard]] constexpr UvMapping uv_mapping(Rotation rotation) noexcept {
    switch (rotation) {
        case Rotation::Rotate90: // image (v, 1 - u)
            return {.origin = {0.0F, 1.0F}, .axis_u = {0.0F, -1.0F}, .axis_v = {1.0F, 0.0F}};
        case Rotation::Rotate180: // image (1 - u, 1 - v)
            return {.origin = {1.0F, 1.0F}, .axis_u = {-1.0F, 0.0F}, .axis_v = {0.0F, -1.0F}};
        case Rotation::Rotate270: // image (1 - v, u)
            return {.origin = {1.0F, 0.0F}, .axis_u = {0.0F, 1.0F}, .axis_v = {-1.0F, 0.0F}};
        case Rotation::None:
            break;
    }
    return {.origin = {0.0F, 0.0F}, .axis_u = {1.0F, 0.0F}, .axis_v = {0.0F, 1.0F}};
}

} // namespace viewport::host

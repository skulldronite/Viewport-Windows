// Converts Desktop Duplication's mouse pointer shapes into protocol::CursorShape.
//
// DXGI reports three kinds of shape: monochrome (an AND mask over an XOR mask, 1 bit each),
// colour (32-bit BGRA with alpha) and masked colour (32-bit, where alpha 0xFF marks pixels that
// XOR with the screen). All three map onto Windows' own cursor form: a colour image plus an AND
// mask. Shapes larger than protocol::k_max_cursor_dimension are shrunk by a whole-number factor.

#pragma once

#include <dxgi1_2.h>

#include <cstddef>
#include <optional>
#include <span>

#include "protocol/control_messages.hpp"

namespace viewport::host {

/// What changed about the mouse pointer since it was last reported.
struct PointerUpdate {
    std::optional<protocol::CursorShape> shape;
    std::optional<bool> visible;

    [[nodiscard]] bool empty() const noexcept { return !shape && !visible; }
};

/// `dpi` is the scaling of the monitor the shape was drawn for (Windows draws the pointer bigger
/// at higher scalings). std::nullopt if the shape's type is unknown or its buffer is smaller
/// than it claims.
[[nodiscard]] std::optional<protocol::CursorShape> to_cursor_shape(
    const DXGI_OUTDUPL_POINTER_SHAPE_INFO& info,
    std::span<const std::byte> buffer,
    UINT dpi = protocol::k_standard_dpi
);

} // namespace viewport::host

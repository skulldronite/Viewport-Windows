#include "client/ui/cursor_image.hpp"

#include <windows.h>

#include <wil/resource.h>

#include <algorithm>
#include <cstddef>
#include <span>
#include <vector>

#include "common/error.hpp"
#include "protocol/control_messages.hpp"

namespace viewport::client {

namespace {

constexpr WORD k_color_bits = 32;
constexpr std::size_t k_bytes_per_pixel = 4;
constexpr std::size_t k_mask_row_alignment = 2; // monochrome bitmap rows are WORD-aligned

/// A top-down 32-bit DIB section holding the cursor's colour pixels.
[[nodiscard]] Result<wil::unique_hbitmap> color_bitmap(const protocol::CursorShape& shape) {
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(info.bmiHeader);
    info.bmiHeader.biWidth = shape.width;
    info.bmiHeader.biHeight = -static_cast<LONG>(shape.height); // negative: top row first
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = k_color_bits;
    info.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    wil::unique_hbitmap bitmap{CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &bits, nullptr, 0)};
    if (!bitmap || bits == nullptr) {
        return std::unexpected{last_win32_error("CreateDIBSection")};
    }
    const std::span destination{
        static_cast<std::byte*>(bits), std::size_t{shape.width} * shape.height * k_bytes_per_pixel
    };
    std::ranges::copy(shape.color, destination.begin());
    return bitmap;
}

/// The AND mask as a monochrome bitmap, re-padded to the WORD-aligned rows Windows expects.
[[nodiscard]] Result<wil::unique_hbitmap> mask_bitmap(const protocol::CursorShape& shape) {
    const std::size_t source_stride = protocol::cursor_mask_stride(shape.width);
    const std::size_t stride =
        (source_stride + k_mask_row_alignment - 1) / k_mask_row_alignment * k_mask_row_alignment;
    std::vector<std::byte> rows(stride * shape.height);
    for (std::size_t y = 0; y < shape.height; ++y) {
        const auto source = std::span{shape.mask}.subspan(y * source_stride, source_stride);
        std::ranges::copy(source, rows.begin() + static_cast<std::ptrdiff_t>(y * stride));
    }
    wil::unique_hbitmap bitmap{CreateBitmap(shape.width, shape.height, 1, 1, rows.data())};
    if (!bitmap) {
        return std::unexpected{last_win32_error("CreateBitmap")};
    }
    return bitmap;
}

} // namespace

Result<wil::unique_hcursor> create_cursor(const protocol::CursorShape& shape) {
    auto color = color_bitmap(shape);
    if (!color) {
        return std::unexpected{std::move(color.error())};
    }
    auto mask = mask_bitmap(shape);
    if (!mask) {
        return std::unexpected{std::move(mask.error())};
    }
    // With alpha, Windows blends the colour by it; without, it applies (screen AND mask) XOR
    // colour. Either way the bitmaps are copied, so they can be freed afterwards.
    ICONINFO info{
        .fIcon = FALSE,
        .xHotspot = shape.hotspot_x,
        .yHotspot = shape.hotspot_y,
        .hbmMask = mask->get(),
        .hbmColor = color->get(),
    };
    wil::unique_hcursor cursor{CreateIconIndirect(&info)};
    if (!cursor) {
        return std::unexpected{last_win32_error("CreateIconIndirect")};
    }
    return cursor;
}

} // namespace viewport::client

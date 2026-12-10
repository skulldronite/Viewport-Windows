#include "client/ui/cursor_scale.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

#include "protocol/control_messages.hpp"

namespace viewport::client {

namespace {

constexpr std::size_t k_bytes_per_pixel = 4;
constexpr std::size_t k_bits_per_byte = 8;
constexpr unsigned k_top_bit = 0x80U;

/// The source pixels [first, last) that target pixel `index` covers along one axis.
struct Span {
    std::uint32_t first = 0;
    std::uint32_t last = 0;
    std::uint32_t centre = 0;
};

[[nodiscard]] Span covered(std::uint32_t index, std::uint32_t from, std::uint32_t to) noexcept {
    const std::uint32_t first = index * from / to;
    const std::uint32_t last = std::max(first + 1, (index + 1) * from / to);
    const std::uint32_t centre = std::min(((2 * index) + 1) * from / (2 * to), from - 1);
    return {.first = first, .last = std::min(last, from), .centre = centre};
}

[[nodiscard]] bool mask_bit(const protocol::CursorShape& shape, std::size_t x, std::size_t y) {
    const std::size_t stride = protocol::cursor_mask_stride(shape.width);
    const auto byte =
        std::to_integer<unsigned>(shape.mask.at((y * stride) + (x / k_bits_per_byte)));
    return (byte & (k_top_bit >> (x % k_bits_per_byte))) != 0;
}

/// The colour of source block `xs` x `ys`: averaged if `blend`, else its centre pixel.
[[nodiscard]] std::array<std::byte, k_bytes_per_pixel>
block_colour(const protocol::CursorShape& shape, Span xs, Span ys, bool blend) {
    std::array<std::byte, k_bytes_per_pixel> colour{};
    if (!blend) {
        const std::size_t offset = ((std::size_t{ys.centre} * shape.width) + xs.centre);
        for (std::size_t channel = 0; channel < k_bytes_per_pixel; ++channel) {
            colour.at(channel) = shape.color.at((offset * k_bytes_per_pixel) + channel);
        }
        return colour;
    }
    std::array<std::uint32_t, k_bytes_per_pixel> sums{};
    std::uint32_t count = 0;
    for (std::uint32_t y = ys.first; y < ys.last; ++y) {
        for (std::uint32_t x = xs.first; x < xs.last; ++x) {
            const std::size_t offset = ((std::size_t{y} * shape.width) + x) * k_bytes_per_pixel;
            for (std::size_t channel = 0; channel < k_bytes_per_pixel; ++channel) {
                sums.at(channel) +=
                    std::to_integer<std::uint32_t>(shape.color.at(offset + channel));
            }
            ++count;
        }
    }
    for (std::size_t channel = 0; channel < k_bytes_per_pixel; ++channel) {
        colour.at(channel) = static_cast<std::byte>((sums.at(channel) + (count / 2)) / count);
    }
    return colour;
}

} // namespace

protocol::CursorShape scale_cursor(const protocol::CursorShape& shape, unsigned target_dpi) {
    if (target_dpi == 0 || target_dpi == shape.dpi || shape.dpi == 0) {
        return shape;
    }
    const auto scaled_side = [&](std::uint16_t side) {
        const std::uint32_t value =
            ((std::uint32_t{side} * target_dpi) + (shape.dpi / 2U)) / shape.dpi;
        return static_cast<std::uint16_t>(std::clamp<std::uint32_t>(value, 1, k_max_scaled_cursor));
    };
    const std::uint16_t width = scaled_side(shape.width);
    const std::uint16_t height = scaled_side(shape.height);
    const std::size_t stride = protocol::cursor_mask_stride(width);

    protocol::CursorShape result{
        .width = width,
        .height = height,
        .hotspot_x = static_cast<std::uint16_t>(std::min<std::uint32_t>(
            std::uint32_t{shape.hotspot_x} * width / shape.width, width - 1U
        )),
        .hotspot_y = static_cast<std::uint16_t>(std::min<std::uint32_t>(
            std::uint32_t{shape.hotspot_y} * height / shape.height, height - 1U
        )),
        .has_alpha = shape.has_alpha,
        .dpi = static_cast<std::uint16_t>(
            std::min<unsigned>(target_dpi, std::numeric_limits<std::uint16_t>::max())
        ),
        .color = std::vector<std::byte>(std::size_t{width} * height * k_bytes_per_pixel),
        .mask = std::vector<std::byte>(stride * height),
    };
    for (std::uint32_t y = 0; y < height; ++y) {
        const Span ys = covered(y, shape.height, height);
        for (std::uint32_t x = 0; x < width; ++x) {
            const Span xs = covered(x, shape.width, width);
            const bool block = (xs.last - xs.first) * (ys.last - ys.first) > 1;
            const auto colour = block_colour(shape, xs, ys, shape.has_alpha && block);
            const std::size_t offset = ((std::size_t{y} * width) + x) * k_bytes_per_pixel;
            std::ranges::copy(colour, result.color.begin() + static_cast<std::ptrdiff_t>(offset));
            if (mask_bit(shape, xs.centre, ys.centre)) {
                result.mask.at((y * stride) + (x / k_bits_per_byte)) |=
                    std::byte{static_cast<std::uint8_t>(k_top_bit >> (x % k_bits_per_byte))};
            }
        }
    }
    return result;
}

} // namespace viewport::client

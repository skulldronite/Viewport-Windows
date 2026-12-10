#include "host/video/pointer_shape.hpp"

#include <dxgi1_2.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "protocol/control_messages.hpp"

namespace viewport::host {

namespace {

constexpr std::size_t k_bytes_per_pixel = 4;
constexpr std::size_t k_alpha = 3;
constexpr std::byte k_opaque{0xFF};
constexpr std::byte k_white{0xFF};
constexpr unsigned k_bits_per_byte = 8;
constexpr unsigned k_top_bit = 0x80;

/// One source pixel in Windows cursor terms.
struct Sample {
    std::array<std::byte, k_bytes_per_pixel> color{};
    bool mask = false; ///< AND bit: keep the screen pixel (then XOR it with `color`).
};

/// Reads a source shape; `height` is the visible height (monochrome stores two masks).
class ShapeReader {
public:
    ShapeReader(
        const DXGI_OUTDUPL_POINTER_SHAPE_INFO& info, std::span<const std::byte> buffer
    ) noexcept
        : m_info{info}, m_buffer{buffer} {}

    [[nodiscard]] UINT height() const noexcept {
        return m_info.Type == DXGI_OUTDUPL_POINTER_SHAPE_TYPE_MONOCHROME ? m_info.Height / 2
                                                                         : m_info.Height;
    }

    [[nodiscard]] bool valid() const noexcept {
        if (m_info.Width == 0 || height() == 0) {
            return false;
        }
        const std::size_t row_bytes =
            m_info.Type == DXGI_OUTDUPL_POINTER_SHAPE_TYPE_MONOCHROME
                ? (std::size_t{m_info.Width} + k_bits_per_byte - 1) / k_bits_per_byte
                : std::size_t{m_info.Width} * k_bytes_per_pixel;
        return m_info.Pitch >= row_bytes
               && std::size_t{m_info.Pitch} * m_info.Height <= m_buffer.size();
    }

    [[nodiscard]] Sample at(UINT x, UINT y) const {
        switch (m_info.Type) {
            case DXGI_OUTDUPL_POINTER_SHAPE_TYPE_MONOCHROME: {
                const bool and_bit = bit(x, y);
                const bool xor_bit = bit(x, y + height());
                const std::byte level = xor_bit ? k_white : std::byte{0};
                return Sample{.color = {level, level, level, std::byte{0}}, .mask = and_bit};
            }
            case DXGI_OUTDUPL_POINTER_SHAPE_TYPE_MASKED_COLOR: {
                auto color = pixel(x, y);
                const bool xor_pixel = color.at(k_alpha) == k_opaque;
                color.at(k_alpha) = std::byte{0};
                return Sample{.color = color, .mask = xor_pixel};
            }
            default: // colour with alpha
                return Sample{.color = pixel(x, y), .mask = false};
        }
    }

private:
    [[nodiscard]] bool bit(UINT x, UINT y) const {
        const auto byte =
            m_buffer.subspan((std::size_t{y} * m_info.Pitch) + (x / k_bits_per_byte), 1).front();
        return (std::to_integer<unsigned>(byte) & (k_top_bit >> (x % k_bits_per_byte))) != 0;
    }

    [[nodiscard]] std::array<std::byte, k_bytes_per_pixel> pixel(UINT x, UINT y) const {
        std::array<std::byte, k_bytes_per_pixel> result{};
        const auto source = m_buffer.subspan(
            (std::size_t{y} * m_info.Pitch) + (std::size_t{x} * k_bytes_per_pixel),
            k_bytes_per_pixel
        );
        std::ranges::copy(source, result.begin());
        return result;
    }

    DXGI_OUTDUPL_POINTER_SHAPE_INFO m_info; // a copy: 28 bytes
    std::span<const std::byte> m_buffer;
};

} // namespace

std::optional<protocol::CursorShape> to_cursor_shape(
    const DXGI_OUTDUPL_POINTER_SHAPE_INFO& info, std::span<const std::byte> buffer, UINT dpi
) {
    const bool known = info.Type == DXGI_OUTDUPL_POINTER_SHAPE_TYPE_MONOCHROME
                       || info.Type == DXGI_OUTDUPL_POINTER_SHAPE_TYPE_COLOR
                       || info.Type == DXGI_OUTDUPL_POINTER_SHAPE_TYPE_MASKED_COLOR;
    const ShapeReader reader{info, buffer};
    if (!known || !reader.valid()) {
        return std::nullopt;
    }

    // Shrink by the smallest whole factor that fits (nearest-neighbour keeps edges crisp).
    const UINT source_width = info.Width;
    const UINT source_height = reader.height();
    const UINT limit = protocol::k_max_cursor_dimension;
    const UINT factor = (std::max(source_width, source_height) + limit - 1) / limit;
    const auto width = static_cast<std::uint16_t>((source_width + factor - 1) / factor);
    const auto height = static_cast<std::uint16_t>((source_height + factor - 1) / factor);
    const std::size_t stride = protocol::cursor_mask_stride(width);

    protocol::CursorShape shape{
        .width = width,
        .height = height,
        .hotspot_x =
            static_cast<std::uint16_t>(std::min<UINT>(info.HotSpot.x / factor, width - 1U)),
        .hotspot_y =
            static_cast<std::uint16_t>(std::min<UINT>(info.HotSpot.y / factor, height - 1U)),
        .has_alpha = info.Type == DXGI_OUTDUPL_POINTER_SHAPE_TYPE_COLOR,
        // Shrinking by `factor` draws it as if for a `factor` times smaller scaling.
        .dpi = static_cast<std::uint16_t>(
            std::clamp<UINT>(dpi / factor, protocol::k_standard_dpi, protocol::k_max_cursor_dpi)
        ),
        .color = std::vector<std::byte>(std::size_t{width} * height * k_bytes_per_pixel),
        .mask = std::vector<std::byte>(stride * height),
    };
    for (UINT y = 0; y < height; ++y) {
        for (UINT x = 0; x < width; ++x) {
            const Sample sample = reader.at(x * factor, y * factor);
            const std::size_t offset = ((std::size_t{y} * width) + x) * k_bytes_per_pixel;
            std::ranges::copy(
                sample.color, shape.color.begin() + static_cast<std::ptrdiff_t>(offset)
            );
            if (sample.mask) {
                shape.mask.at((y * stride) + (x / k_bits_per_byte)) |=
                    std::byte{static_cast<std::uint8_t>(k_top_bit >> (x % k_bits_per_byte))};
            }
        }
    }
    return shape;
}

} // namespace viewport::host

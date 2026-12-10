#include "client/ui/cursor_scale.hpp"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <vector>

#include "protocol/control_messages.hpp"

namespace viewport::client {
namespace {

constexpr std::size_t k_bytes_per_pixel = 4;

/// A `size` x `size` pointer drawn for `dpi`, every pixel's blue value set by `blue(x, y)`, the
/// AND mask set on the left half.
template <typename Blue>
[[nodiscard]] protocol::CursorShape
pointer(std::uint16_t size, std::uint16_t dpi, bool alpha, Blue blue) {
    const std::size_t stride = protocol::cursor_mask_stride(size);
    protocol::CursorShape shape{
        .width = size,
        .height = size,
        .hotspot_x = static_cast<std::uint16_t>(size / 2),
        .hotspot_y = static_cast<std::uint16_t>(size / 2),
        .has_alpha = alpha,
        .dpi = dpi,
        .color = std::vector<std::byte>(std::size_t{size} * size * k_bytes_per_pixel),
        .mask = std::vector<std::byte>(stride * size),
    };
    for (std::size_t y = 0; y < size; ++y) {
        for (std::size_t x = 0; x < size; ++x) {
            shape.color.at(((y * size) + x) * k_bytes_per_pixel) =
                static_cast<std::byte>(blue(x, y));
            if (x < size / 2U) {
                shape.mask.at((y * stride) + (x / 8)) |= static_cast<std::byte>(0x80U >> (x % 8));
            }
        }
    }
    return shape;
}

[[nodiscard]] unsigned blue_at(const protocol::CursorShape& shape, std::size_t x, std::size_t y) {
    return std::to_integer<unsigned>(shape.color.at(((y * shape.width) + x) * k_bytes_per_pixel));
}

[[nodiscard]] bool mask_at(const protocol::CursorShape& shape, std::size_t x, std::size_t y) {
    const std::size_t stride = protocol::cursor_mask_stride(shape.width);
    return (std::to_integer<unsigned>(shape.mask.at((y * stride) + (x / 8))) & (0x80U >> (x % 8)))
           != 0;
}

TEST(CursorScaleTest, SameScalingLeavesThePointerAlone) {
    const auto shape = pointer(32, 96, true, [](std::size_t x, std::size_t) { return x; });
    EXPECT_EQ(scale_cursor(shape, 96), shape);
}

TEST(CursorScaleTest, A200PercentPointerIsHalvedOnA100PercentLaptop) {
    // Columns alternate 0 and 200: each 2x2 block averages to 100.
    const auto shape =
        pointer(64, 192, true, [](std::size_t x, std::size_t) { return x % 2 == 0 ? 0 : 200; });
    const auto scaled = scale_cursor(shape, 96);
    EXPECT_EQ(scaled.width, 32);
    EXPECT_EQ(scaled.height, 32);
    EXPECT_EQ(scaled.dpi, 96);
    EXPECT_EQ(scaled.hotspot_x, 16);
    EXPECT_EQ(scaled.hotspot_y, 16);
    EXPECT_EQ(scaled.color.size(), std::size_t{32} * 32 * k_bytes_per_pixel);
    EXPECT_EQ(blue_at(scaled, 0, 0), 100U);
    EXPECT_EQ(blue_at(scaled, 31, 31), 100U);
    EXPECT_TRUE(mask_at(scaled, 15, 0));
    EXPECT_FALSE(mask_at(scaled, 16, 0));
}

TEST(CursorScaleTest, InvertingPointersAreNotBlended) {
    // Without alpha, colour and mask XOR with the screen: averaging would invent new effects.
    const auto shape =
        pointer(64, 192, false, [](std::size_t x, std::size_t) { return x % 2 == 0 ? 0 : 200; });
    const auto scaled = scale_cursor(shape, 96);
    const unsigned value = blue_at(scaled, 3, 3);
    EXPECT_TRUE(value == 0 || value == 200) << value;
}

TEST(CursorScaleTest, A100PercentPointerIsDoubledOnA200PercentLaptop) {
    const auto shape = pointer(32, 96, true, [](std::size_t x, std::size_t) { return x * 4; });
    const auto scaled = scale_cursor(shape, 192);
    EXPECT_EQ(scaled.width, 64);
    EXPECT_EQ(scaled.hotspot_x, 32);
    EXPECT_EQ(blue_at(scaled, 10, 0), 20U); // source column 5, repeated
    EXPECT_EQ(blue_at(scaled, 11, 0), 20U);
    EXPECT_TRUE(mask_at(scaled, 31, 0));
    EXPECT_FALSE(mask_at(scaled, 32, 0));
}

TEST(CursorScaleTest, OddScalingsRoundTheSize) {
    const auto shape = pointer(48, 144, true, [](std::size_t, std::size_t) { return 50; });
    const auto scaled = scale_cursor(shape, 120); // 150 % host, 125 % laptop
    EXPECT_EQ(scaled.width, 40);
    EXPECT_EQ(scaled.height, 40);
    EXPECT_EQ(blue_at(scaled, 39, 39), 50U);
    EXPECT_LT(scaled.hotspot_x, scaled.width);
}

TEST(CursorScaleTest, TinyPointersKeepAtLeastOnePixel) {
    const auto shape = pointer(1, 960, true, [](std::size_t, std::size_t) { return 7; });
    const auto scaled = scale_cursor(shape, 96);
    EXPECT_EQ(scaled.width, 1);
    EXPECT_EQ(scaled.height, 1);
    EXPECT_EQ(blue_at(scaled, 0, 0), 7U);
}

} // namespace
} // namespace viewport::client

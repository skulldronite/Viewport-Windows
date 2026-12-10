#include "host/video/pointer_shape.hpp"

#include <dxgi1_2.h>

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <vector>

#include "protocol/control_messages.hpp"

namespace viewport::host {
namespace {

[[nodiscard]] DXGI_OUTDUPL_POINTER_SHAPE_INFO
shape_info(UINT type, UINT width, UINT height, UINT pitch, POINT hotspot = {}) {
    DXGI_OUTDUPL_POINTER_SHAPE_INFO info{};
    info.Type = type;
    info.Width = width;
    info.Height = height;
    info.Pitch = pitch;
    info.HotSpot = hotspot;
    return info;
}

[[nodiscard]] bool mask_bit(const protocol::CursorShape& shape, std::size_t x, std::size_t y) {
    const auto byte = shape.mask.at((y * protocol::cursor_mask_stride(shape.width)) + (x / 8));
    return (std::to_integer<unsigned>(byte) & (0x80U >> (x % 8))) != 0;
}

[[nodiscard]] std::byte blue_at(const protocol::CursorShape& shape, std::size_t x, std::size_t y) {
    return shape.color.at(((y * shape.width) + x) * 4);
}

TEST(PointerShapeTest, MonochromeSplitsIntoMaskAndColour) {
    // 2x1 visible: AND row 0b10..., XOR row 0b11... -> pixel 0 inverts, pixel 1 is white.
    const std::vector<std::byte> buffer{std::byte{0x80}, std::byte{0xC0}};
    const auto shape =
        to_cursor_shape(shape_info(DXGI_OUTDUPL_POINTER_SHAPE_TYPE_MONOCHROME, 2, 2, 1), buffer);
    ASSERT_TRUE(shape.has_value());
    EXPECT_EQ(shape->width, 2);
    EXPECT_EQ(shape->height, 1);
    EXPECT_FALSE(shape->has_alpha);
    EXPECT_TRUE(mask_bit(*shape, 0, 0));
    EXPECT_FALSE(mask_bit(*shape, 1, 0));
    EXPECT_EQ(blue_at(*shape, 0, 0), std::byte{0xFF});
    EXPECT_EQ(blue_at(*shape, 1, 0), std::byte{0xFF});
}

TEST(PointerShapeTest, ColourKeepsAlpha) {
    const std::vector<std::byte> buffer{std::byte{1}, std::byte{2}, std::byte{3}, std::byte{0x80}};
    const auto shape =
        to_cursor_shape(shape_info(DXGI_OUTDUPL_POINTER_SHAPE_TYPE_COLOR, 1, 1, 4), buffer);
    ASSERT_TRUE(shape.has_value());
    EXPECT_TRUE(shape->has_alpha);
    EXPECT_EQ(shape->color, buffer);
    EXPECT_FALSE(mask_bit(*shape, 0, 0));
}

TEST(PointerShapeTest, MaskedColourMarksXorPixels) {
    const std::vector<std::byte> buffer{
        std::byte{9},
        std::byte{9},
        std::byte{9},
        std::byte{0xFF}, // XOR with the screen
        std::byte{5},
        std::byte{5},
        std::byte{5},
        std::byte{0x00}, // replace the screen
    };
    const auto shape =
        to_cursor_shape(shape_info(DXGI_OUTDUPL_POINTER_SHAPE_TYPE_MASKED_COLOR, 2, 1, 8), buffer);
    ASSERT_TRUE(shape.has_value());
    EXPECT_FALSE(shape->has_alpha);
    EXPECT_TRUE(mask_bit(*shape, 0, 0));
    EXPECT_FALSE(mask_bit(*shape, 1, 0));
    EXPECT_EQ(shape->color.at(3), std::byte{0}); // alpha cleared: the mask decides
}

TEST(PointerShapeTest, LargeShapesShrinkToFit) {
    constexpr UINT k_side = 256; // the largest accessibility cursor
    const std::vector<std::byte> buffer(std::size_t{k_side} * k_side * 4, std::byte{0x40});
    const auto shape = to_cursor_shape(
        shape_info(
            DXGI_OUTDUPL_POINTER_SHAPE_TYPE_COLOR, k_side, k_side, k_side * 4, {.x = 255, .y = 3}
        ),
        buffer
    );
    ASSERT_TRUE(shape.has_value());
    EXPECT_LE(shape->width, protocol::k_max_cursor_dimension);
    EXPECT_EQ(shape->width, 86); // 256 / 3, rounded up
    EXPECT_EQ(shape->hotspot_x, 85);
    EXPECT_EQ(shape->hotspot_y, 1);
    EXPECT_EQ(shape->color.size(), std::size_t{86} * 86 * 4);
}

TEST(PointerShapeTest, ScalingTravelsWithTheShapeAndFollowsShrinking) {
    const std::vector<std::byte> normal_buffer(std::size_t{64} * 64 * 4, std::byte{0x40});
    const auto normal = to_cursor_shape(
        shape_info(DXGI_OUTDUPL_POINTER_SHAPE_TYPE_COLOR, 64, 64, 64 * 4), normal_buffer, 192
    );
    ASSERT_TRUE(normal.has_value());
    EXPECT_EQ(normal->dpi, 192); // a 200 % monitor's pointer, sent as it is

    constexpr UINT k_side = 192; // too big: halved, so it now matches 100 %
    const std::vector<std::byte> large(std::size_t{k_side} * k_side * 4, std::byte{0x40});
    const auto shrunk = to_cursor_shape(
        shape_info(DXGI_OUTDUPL_POINTER_SHAPE_TYPE_COLOR, k_side, k_side, k_side * 4), large, 192
    );
    ASSERT_TRUE(shrunk.has_value());
    EXPECT_EQ(shrunk->width, 96);
    EXPECT_EQ(shrunk->dpi, 96);
}

TEST(PointerShapeTest, RejectsShortBuffersAndUnknownTypes) {
    const std::vector<std::byte> buffer(15);
    EXPECT_FALSE(
        to_cursor_shape(shape_info(DXGI_OUTDUPL_POINTER_SHAPE_TYPE_COLOR, 2, 2, 8), buffer)
    );
    EXPECT_FALSE(
        to_cursor_shape(shape_info(DXGI_OUTDUPL_POINTER_SHAPE_TYPE_COLOR, 2, 2, 4), buffer)
    );
    EXPECT_FALSE(to_cursor_shape(shape_info(0x10, 1, 1, 4), buffer));
    EXPECT_FALSE(
        to_cursor_shape(shape_info(DXGI_OUTDUPL_POINTER_SHAPE_TYPE_COLOR, 0, 1, 4), buffer)
    );
}

} // namespace
} // namespace viewport::host

#include "client/input/input_mapping.hpp"

#include <windows.h>

#include <gtest/gtest.h>

#include <cstdint>
#include <optional>

#include "client/video/letterbox.hpp"
#include "protocol/input_events.hpp"

namespace viewport::client {
namespace {

/// A key message's lParam: scan code in bits 16-23, extended flag in bit 24.
[[nodiscard]] LPARAM key_lparam(std::uint8_t scan_code, bool extended) {
    const auto bits = (std::uint32_t{scan_code} << 16U) | (extended ? 1U << 24U : 0U) | 1U;
    return static_cast<LPARAM>(bits);
}

TEST(LetterboxTest, FitsTheWidthOrTheHeightAndCentres) {
    const PictureRect wide = fit_picture(2000.0F, 1000.0F, 1920.0F, 1080.0F); // pillarbox
    EXPECT_FLOAT_EQ(wide.height, 1000.0F);
    EXPECT_NEAR(wide.width, 1777.78F, 0.01F);
    EXPECT_NEAR(wide.left, (2000.0F - wide.width) / 2.0F, 0.001F);
    EXPECT_FLOAT_EQ(wide.top, 0.0F);

    const PictureRect tall = fit_picture(1000.0F, 1000.0F, 1920.0F, 1080.0F); // letterbox
    EXPECT_FLOAT_EQ(tall.width, 1000.0F);
    EXPECT_FLOAT_EQ(tall.left, 0.0F);
    EXPECT_GT(tall.top, 0.0F);

    const PictureRect empty = fit_picture(0.0F, 100.0F, 1920.0F, 1080.0F);
    EXPECT_FLOAT_EQ(empty.width, 0.0F);
}

TEST(LetterboxTest, WithoutEnlargingASmallerPictureStaysPixelForPixel) {
    // A 1600 x 900 PC in a 2560 x 1440 window: centred at its own size.
    const PictureRect actual = fit_picture(2560.0F, 1440.0F, 1600.0F, 900.0F, false);
    EXPECT_FLOAT_EQ(actual.width, 1600.0F);
    EXPECT_FLOAT_EQ(actual.height, 900.0F);
    EXPECT_FLOAT_EQ(actual.left, 480.0F);
    EXPECT_FLOAT_EQ(actual.top, 270.0F);

    // A bigger picture still shrinks to fit.
    const PictureRect shrunk = fit_picture(1280.0F, 720.0F, 1600.0F, 900.0F, false);
    EXPECT_FLOAT_EQ(shrunk.width, 1280.0F);
    EXPECT_FLOAT_EQ(shrunk.height, 720.0F);
}

TEST(InputMappingTest, KeysComeFromTheScanCodeAndExtendedBit) {
    const auto a = key_event_from_message(WM_KEYDOWN, 'A', key_lparam(0x1E, false));
    ASSERT_TRUE(a.has_value());
    EXPECT_EQ(*a, (protocol::KeyEvent{.scan_code = 0x1E, .extended = false, .pressed = true}));

    const auto right_alt = key_event_from_message(WM_SYSKEYUP, VK_MENU, key_lparam(0x38, true));
    ASSERT_TRUE(right_alt.has_value());
    EXPECT_EQ(
        *right_alt, (protocol::KeyEvent{.scan_code = 0x38, .extended = true, .pressed = false})
    );

    EXPECT_FALSE(key_event_from_message(WM_CHAR, 'a', key_lparam(0x1E, false)).has_value());
}

TEST(InputMappingTest, MissingScanCodesAreLookedUp) {
    // VK_ESCAPE has scan code 1 on every layout.
    const auto escape = key_event_from_message(WM_KEYDOWN, VK_ESCAPE, key_lparam(0, false));
    ASSERT_TRUE(escape.has_value());
    EXPECT_EQ(escape->scan_code, 0x01);
}

TEST(InputMappingTest, PointerMapsAcrossThePictureOnly) {
    const PictureRect picture{.left = 100.0F, .top = 0.0F, .width = 800.0F, .height = 450.0F};
    const auto first = pointer_position(POINT{.x = 100, .y = 0}, picture, false);
    ASSERT_TRUE(first.has_value());
    EXPECT_LE(first->x, 50);
    EXPECT_LE(first->y, 80);

    const auto last = pointer_position(POINT{.x = 899, .y = 449}, picture, false);
    ASSERT_TRUE(last.has_value());
    EXPECT_GE(last->x, 65'450);
    EXPECT_GE(last->y, 65'400);

    const auto middle = pointer_position(POINT{.x = 500, .y = 225}, picture, false);
    ASSERT_TRUE(middle.has_value());
    EXPECT_NEAR(middle->x, 32'768, 100);

    // The black bar beside the picture: ignored, unless a drag pins it to the edge.
    EXPECT_FALSE(pointer_position(POINT{.x = 50, .y = 10}, picture, false).has_value());
    const auto pinned = pointer_position(POINT{.x = 50, .y = 10}, picture, true);
    ASSERT_TRUE(pinned.has_value());
    EXPECT_EQ(pinned->x, 0);
}

TEST(InputMappingTest, ButtonsAreIdentified) {
    EXPECT_EQ(
        button_event_from_message(WM_RBUTTONDOWN, 0),
        (protocol::MouseButtonEvent{.button = protocol::MouseButton::Right, .pressed = true})
    );
    EXPECT_EQ(
        button_event_from_message(WM_XBUTTONUP, MAKEWPARAM(0, XBUTTON2)),
        (protocol::MouseButtonEvent{.button = protocol::MouseButton::X2, .pressed = false})
    );
    EXPECT_FALSE(button_event_from_message(WM_MOUSEMOVE, 0).has_value());
}

} // namespace
} // namespace viewport::client

// The info icon: an i in a circle on the window's background.

#include <windows.h>

#include <gtest/gtest.h>

#include <wil/resource.h>

#include "ui/info_button.hpp"
#include "ui/theme_palette.hpp"

namespace viewport::ui {
namespace {

constexpr int k_side = 56;

[[nodiscard]] bool is_background(COLORREF colour) {
    return colour == theme::k_window;
}

TEST(InfoIconTest, IsACircleAroundAnI) {
    const auto screen = wil::GetDC(nullptr);
    const wil::unique_hdc memory{CreateCompatibleDC(screen.get())};
    const wil::unique_hbitmap bitmap{CreateCompatibleBitmap(screen.get(), k_side, k_side)};
    const auto selected = wil::SelectObject(memory.get(), bitmap.get());

    draw_info_icon(
        memory.get(), {.left = 0, .top = 0, .right = k_side, .bottom = k_side}, {.dark = true}
    );

    const auto at = [&memory](int x, int y) {
        return GetPixel(memory.get(), x, y);
    };
    const int middle = k_side / 2;
    EXPECT_TRUE(is_background(at(0, 0)));
    EXPECT_FALSE(is_background(at(middle, middle + 4)));  // the stem
    EXPECT_FALSE(is_background(at(middle, middle - 11))); // the dot
    EXPECT_TRUE(is_background(at(middle - 12, middle)));  // inside the circle, beside the i
    bool ring = false;
    for (int x = 0; x < k_side / 4; ++x) {
        ring = ring || !is_background(at(x, middle));
    }
    EXPECT_TRUE(ring);
}

} // namespace
} // namespace viewport::ui

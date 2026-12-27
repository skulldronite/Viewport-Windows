#include "ui/theme_palette.hpp"

#include <gtest/gtest.h>

#include <windows.h>

#include <cmath>

namespace viewport::ui::theme {
namespace {

/// Relative luminance and contrast ratio as WCAG 2 defines them.
[[nodiscard]] double channel(int value) {
    const double part = value / 255.0;
    return part <= 0.04045 ? part / 12.92 : std::pow((part + 0.055) / 1.055, 2.4);
}

[[nodiscard]] double luminance(COLORREF colour) {
    return (0.2126 * channel(GetRValue(colour))) + (0.7152 * channel(GetGValue(colour)))
           + (0.0722 * channel(GetBValue(colour)));
}

[[nodiscard]] double contrast(COLORREF foreground, COLORREF background) {
    return (luminance(foreground) + 0.05) / (luminance(background) + 0.05);
}

TEST(ThemePaletteTest, TextIsReadableOnEverySurface) {
    for (const COLORREF surface : {k_window, k_field, k_button, k_button_hot}) {
        EXPECT_GE(contrast(k_text, surface), 7.0);
    }
    EXPECT_GE(contrast(k_text, k_button_pressed), 4.5);
    EXPECT_GE(contrast(k_text_muted, k_window), 4.5);
}

TEST(ThemePaletteTest, DisabledTextCanBeReadButLooksDisabled) {
    for (const COLORREF surface : {k_window, k_field}) {
        EXPECT_GE(contrast(k_text_disabled, surface), 3.0);
        EXPECT_LT(contrast(k_text_disabled, surface), contrast(k_text_muted, surface));
    }
}

TEST(ThemePaletteTest, OutlinesAndMarksStandOut) {
    EXPECT_GE(contrast(k_border, k_window), 3.0);
    EXPECT_GE(contrast(k_accent, k_field), 4.5);
}

} // namespace
} // namespace viewport::ui::theme

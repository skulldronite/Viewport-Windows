// The parts of screen matching that need no real screen change.

#include <gtest/gtest.h>

#include <array>

#include "host/display/display_matcher.hpp"
#include "host/display/display_mode.hpp"
#include "host/display/display_scale.hpp"

namespace viewport::host {
namespace {

// A display whose recommended zoom is 225 % (five steps above 100 %), as a 2560 x 1600 handheld.
constexpr ScaleSteps k_handheld{.minimum = -5, .current = 0, .maximum = 0};

TEST(DisplayScaleTest, ReadsThePercentFromTheSteps) {
    EXPECT_EQ(current_percent(k_handheld), 225);
    EXPECT_EQ(current_percent({.minimum = -5, .current = -5, .maximum = 0}), 100);
    EXPECT_EQ(current_percent({.minimum = 0, .current = 2, .maximum = 3}), 150);
    EXPECT_EQ(current_percent({.minimum = 1, .current = 0, .maximum = 0}), std::nullopt);
    EXPECT_EQ(current_percent({.minimum = -40, .current = 0, .maximum = 0}), std::nullopt);
}

TEST(DisplayScaleTest, StepsToTheNearestOfferedLevel) {
    EXPECT_EQ(relative_step(k_handheld, 100), -5);
    EXPECT_EQ(relative_step(k_handheld, 225), 0);
    EXPECT_EQ(relative_step(k_handheld, 140), -3); // 150 %
    EXPECT_EQ(relative_step(k_handheld, 500), 0);  // the display offers no more than 225 %
}

TEST(DisplayModeTest, PrefersSixtyHertzThenTheFastest) {
    constexpr std::array<DisplayMode, 4> k_offered{
        {
            {.width = 1600, .height = 900, .frequency = 144},
            {.width = 1600, .height = 900, .frequency = 60},
            {.width = 1920, .height = 1080, .frequency = 120},
            {.width = 1920, .height = 1080, .frequency = 144},
        },
    };
    EXPECT_EQ(choose_mode(k_offered, 1600, 900), k_offered.at(1));
    EXPECT_EQ(choose_mode(k_offered, 1920, 1080), k_offered.at(3));
    EXPECT_EQ(choose_mode(k_offered, 1440, 900), std::nullopt);
}

TEST(DisplayRestoreNoteTest, RemembersTheZoom) {
    EXPECT_EQ(parse_restore_note(format_restore_note(225)), 225);
    EXPECT_EQ(parse_restore_note("scale=110\n"), std::nullopt);
    EXPECT_EQ(parse_restore_note("nonsense"), std::nullopt);
    EXPECT_EQ(parse_restore_note(""), std::nullopt);
}

} // namespace
} // namespace viewport::host

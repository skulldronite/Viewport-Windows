#include "crypto/replay_window.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <limits>

namespace viewport::crypto {
namespace {

constexpr std::uint64_t k_window = ReplayWindow::k_size;

TEST(ReplayWindowTest, AcceptsTheFirstCounterWhateverItIs) {
    ReplayWindow zero;
    EXPECT_TRUE(zero.accept(0));

    ReplayWindow large;
    EXPECT_TRUE(large.accept(1'000'000));
}

TEST(ReplayWindowTest, RejectsDuplicates) {
    ReplayWindow window;
    EXPECT_TRUE(window.accept(5));
    EXPECT_FALSE(window.accept(5));
    EXPECT_TRUE(window.accept(6));
    EXPECT_FALSE(window.accept(5));
    EXPECT_FALSE(window.accept(6));
}

TEST(ReplayWindowTest, AcceptsReorderedCountersOnce) {
    ReplayWindow window;
    EXPECT_TRUE(window.accept(10));
    EXPECT_TRUE(window.accept(8));
    EXPECT_TRUE(window.accept(9));
    EXPECT_FALSE(window.accept(8));
    EXPECT_FALSE(window.accept(9));
}

TEST(ReplayWindowTest, RejectsCountersOlderThanTheWindow) {
    ReplayWindow window;
    EXPECT_TRUE(window.accept(k_window + 100));
    EXPECT_TRUE(window.accept(101));  // age k_window - 1: the oldest still inside
    EXPECT_FALSE(window.accept(100)); // age k_window: just outside
    EXPECT_FALSE(window.accept(0));
}

TEST(ReplayWindowTest, JumpBeyondTheWindowForgetsOlderHistory) {
    ReplayWindow window;
    EXPECT_TRUE(window.accept(1));
    EXPECT_TRUE(window.accept(1 + 10 * k_window));
    EXPECT_FALSE(window.accept(1));
    EXPECT_TRUE(window.accept(10 * k_window)); // just behind the new newest
}

TEST(ReplayWindowTest, ShiftKeepsHistoryWithinTheWindow) {
    ReplayWindow window;
    EXPECT_TRUE(window.accept(100));
    EXPECT_TRUE(window.accept(100 + k_window - 1)); // 100 is now the oldest inside
    EXPECT_FALSE(window.accept(100));
    EXPECT_TRUE(window.accept(101));
}

TEST(ReplayWindowTest, IsAcceptableDoesNotRecord) {
    ReplayWindow window;
    EXPECT_TRUE(window.is_acceptable(3));
    EXPECT_TRUE(window.is_acceptable(3));
    EXPECT_TRUE(window.accept(3));
    EXPECT_FALSE(window.is_acceptable(3));
}

TEST(ReplayWindowTest, LongInOrderSequenceIsAccepted) {
    ReplayWindow window;
    for (std::uint64_t counter = 0; counter < 3 * k_window; ++counter) {
        ASSERT_TRUE(window.accept(counter)) << counter;
    }
    for (std::uint64_t counter = 2 * k_window; counter < 3 * k_window; ++counter) {
        ASSERT_FALSE(window.accept(counter)) << counter;
    }
}

TEST(ReplayWindowTest, HandlesTheLargestCounter) {
    constexpr auto k_max = std::numeric_limits<std::uint64_t>::max();
    ReplayWindow window;
    EXPECT_TRUE(window.accept(k_max - 1));
    EXPECT_TRUE(window.accept(k_max));
    EXPECT_FALSE(window.accept(k_max));
    EXPECT_FALSE(window.accept(k_max - 1));
}

} // namespace
} // namespace viewport::crypto

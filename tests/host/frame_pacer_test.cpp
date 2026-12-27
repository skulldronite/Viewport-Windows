#include "host/video/frame_pacer.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>
#include <random>

namespace viewport::host {
namespace {

using namespace std::chrono_literals;
using Clock = FramePacer::Clock;

constexpr auto k_sixty = std::chrono::duration_cast<Clock::duration>(1s) / 60;

/// Frames encoded in one simulated second when desktop images arrive every `period` (plus up to
/// `jitter` of random delay) and each is encoded as soon as the pacer allows.
[[nodiscard]] int frames_in_one_second(Clock::duration period, Clock::duration jitter = {}) {
    FramePacer pacer{k_sixty};
    // NOLINTNEXTLINE(bugprone-random-generator-seed): a fixed seed keeps the test repeatable.
    std::mt19937 random{3};
    std::uniform_int_distribution<Clock::rep> delay{0, jitter.count()};
    const Clock::time_point start{};
    // Settle for a second first, then count the next one.
    int frames = 0;
    for (Clock::time_point arrival = start; arrival < start + 2s; arrival += period) {
        const Clock::time_point now = arrival + Clock::duration{delay(random)};
        if (pacer.ready(now)) {
            pacer.on_frame(now);
            if (now >= start + 1s) {
                ++frames;
            }
        }
    }
    return frames;
}

TEST(FramePacerTest, A144HzDesktopStreamsAtSixty) {
    // The old "interval after the last frame" rule gave about 48 here (DEFERRED-1).
    const auto period = std::chrono::duration_cast<Clock::duration>(1s) / 144;
    EXPECT_NEAR(frames_in_one_second(period), 60, 1);
}

TEST(FramePacerTest, ASixtyHzDesktopIsNotHalvedByJitter) {
    EXPECT_NEAR(frames_in_one_second(k_sixty, 1500us), 60, 1);
}

TEST(FramePacerTest, SlowerDesktopsAreSentAsTheyCome) {
    const auto thirty = std::chrono::duration_cast<Clock::duration>(1s) / 30;
    EXPECT_EQ(frames_in_one_second(thirty), 30);
}

TEST(FramePacerTest, NeverFasterThanTheRate) {
    const auto flood = std::chrono::duration_cast<Clock::duration>(1s) / 1000;
    EXPECT_NEAR(frames_in_one_second(flood), 60, 1);
}

TEST(FramePacerTest, WaitCountsDownToAnEarlyStart) {
    FramePacer pacer{k_sixty};
    const Clock::time_point start{};
    EXPECT_TRUE(pacer.ready(start));
    EXPECT_EQ(pacer.wait(start), Clock::duration::zero());

    pacer.on_frame(start);
    pacer.on_frame(start); // the one frame that may run ahead
    EXPECT_FALSE(pacer.ready(start + 5ms));
    const auto left = pacer.wait(start + 5ms);
    EXPECT_EQ(left, k_sixty - 5ms);
    EXPECT_TRUE(pacer.ready(start + 5ms + left));
}

TEST(FramePacerTest, TwoImagesCloseTogetherAreBothSent) {
    FramePacer pacer{k_sixty};
    const Clock::time_point start{};
    pacer.on_frame(start);
    const Clock::time_point pair = start + (3 * k_sixty);
    ASSERT_TRUE(pacer.ready(pair));
    pacer.on_frame(pair);
    EXPECT_TRUE(pacer.ready(pair + 7ms)); // one refresh later at 144 Hz
}
TEST(FramePacerTest, ALateFrameDoesNotHoldBackTheNext) {
    FramePacer pacer{k_sixty};
    const Clock::time_point start{};
    pacer.on_frame(start);
    pacer.on_frame(start + k_sixty + 5ms); // 5 ms late for its slot
    // Due two intervals after the start, although the late frame booked a later slot.
    EXPECT_TRUE(pacer.ready(start + (2 * k_sixty)));
}

TEST(FramePacerTest, AfterAPauseTheGridRestarts) {
    FramePacer pacer{k_sixty};
    const Clock::time_point start{};
    pacer.on_frame(start);
    const Clock::time_point resumed = start + 1s; // the desktop did not change for a second
    ASSERT_TRUE(pacer.ready(resumed));
    pacer.on_frame(resumed);
    ASSERT_TRUE(pacer.ready(resumed));
    pacer.on_frame(resumed);
    // No burst of "missed" slots: a third frame waits a whole interval.
    EXPECT_FALSE(pacer.ready(resumed + 10ms));
    EXPECT_TRUE(pacer.ready(resumed + k_sixty));
}
} // namespace
} // namespace viewport::host

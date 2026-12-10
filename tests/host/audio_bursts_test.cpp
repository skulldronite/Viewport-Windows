#include "host/audio/audio_bursts.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <vector>

namespace viewport::host {
namespace {

TEST(AudioBurstsTest, SilenceAloneSendsNothing) {
    AudioBursts bursts;
    for (int frame = 0; frame < 100; ++frame) {
        EXPECT_FALSE(bursts.on_frame(true).send);
    }
}

TEST(AudioBurstsTest, SoundStartsANumberedBurstCountingFromZero) {
    AudioBursts bursts;
    const auto first = bursts.on_frame(false);
    EXPECT_TRUE(first.send);
    EXPECT_TRUE(first.new_burst);
    EXPECT_EQ(first.sequence, 0U);
    const auto second = bursts.on_frame(false);
    EXPECT_TRUE(second.send);
    EXPECT_FALSE(second.new_burst);
    EXPECT_EQ(second.sequence, 1U);
    EXPECT_EQ(second.burst, first.burst);
}

TEST(AudioBurstsTest, ATailOfSilenceIsSentThenSendingStops) {
    AudioBursts bursts;
    (void)bursts.on_frame(false);
    for (std::uint32_t frame = 0; frame < k_silence_tail_frames; ++frame) {
        EXPECT_TRUE(bursts.on_frame(true).send) << frame;
    }
    EXPECT_FALSE(bursts.on_frame(true).send);
    EXPECT_FALSE(bursts.on_frame(true).send);
}

TEST(AudioBurstsTest, ShortPausesStayInTheSameBurst) {
    AudioBursts bursts;
    const auto start = bursts.on_frame(false);
    for (int frame = 0; frame < 5; ++frame) {
        (void)bursts.on_frame(true);
    }
    const auto again = bursts.on_frame(false);
    EXPECT_FALSE(again.new_burst);
    EXPECT_EQ(again.burst, start.burst);
    EXPECT_EQ(again.sequence, 6U);
}

TEST(AudioBurstsTest, SoundAfterTheTailStartsTheNextBurst) {
    AudioBursts bursts;
    const auto first = bursts.on_frame(false);
    for (std::uint32_t frame = 0; frame <= k_silence_tail_frames; ++frame) {
        (void)bursts.on_frame(true);
    }
    const auto next = bursts.on_frame(false);
    EXPECT_TRUE(next.new_burst);
    EXPECT_EQ(next.burst, static_cast<std::uint8_t>(first.burst + 1));
    EXPECT_EQ(next.sequence, 0U);
}

TEST(AudioBurstsTest, SilenceDetectionIgnoresInaudibleNoise) {
    const std::vector<float> quiet(960, k_silence_level / 2);
    EXPECT_TRUE(is_silent(quiet));
    std::vector<float> one_sample = quiet;
    one_sample.at(500) = 0.01F;
    EXPECT_FALSE(is_silent(one_sample));
}

} // namespace
} // namespace viewport::host

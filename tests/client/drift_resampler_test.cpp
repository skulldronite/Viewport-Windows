#include "client/audio/drift_resampler.hpp"

#include <gtest/gtest.h>

#include <cstddef>
#include <vector>

namespace viewport::client {
namespace {

/// Stereo pairs whose left value is the pair's index and right value its negative.
[[nodiscard]] std::vector<float> ramp(std::size_t first, std::size_t pairs) {
    std::vector<float> samples;
    for (std::size_t index = first; index < first + pairs; ++index) {
        samples.push_back(static_cast<float>(index));
        samples.push_back(-static_cast<float>(index));
    }
    return samples;
}

TEST(DriftResamplerTest, UnchangedSpeedPassesSamplesThrough) {
    DriftResampler resampler;
    resampler.push(ramp(0, 480));
    resampler.push(ramp(480, 480));
    std::vector<float> output(std::size_t{2} * 600);
    ASSERT_EQ(resampler.pull(output, 1.0), output.size());
    for (std::size_t pair = 0; pair < 600; ++pair) {
        EXPECT_FLOAT_EQ(output.at(pair * 2), static_cast<float>(pair));
        EXPECT_FLOAT_EQ(output.at((pair * 2) + 1), -static_cast<float>(pair));
    }
    // The rest continues exactly where it stopped.
    std::vector<float> rest(std::size_t{2} * 10);
    ASSERT_EQ(resampler.pull(rest, 1.0), rest.size());
    EXPECT_FLOAT_EQ(rest.front(), 600.0F);
}

TEST(DriftResamplerTest, StopsWhenItRunsOutOfSound) {
    DriftResampler resampler;
    resampler.push(ramp(0, 10));
    std::vector<float> output(std::size_t{2} * 50);
    // The last pair is kept back until the next one arrives (it interpolates towards it).
    EXPECT_EQ(resampler.pull(output, 1.0), 2U * 9U);
}

TEST(DriftResamplerTest, FasterSpeedConsumesMoreThanItProduces) {
    DriftResampler resampler;
    for (std::size_t frame = 0; frame < 10; ++frame) {
        resampler.push(ramp(frame * 480, 480));
    }
    std::vector<float> output(std::size_t{2} * 1000);
    ASSERT_EQ(resampler.pull(output, 1.005), output.size());
    // 1000 pairs at 0.5 % faster reach about pair 1004.5, interpolated smoothly.
    EXPECT_NEAR(output.at(std::size_t{2} * 999), 999.0 * 1.005, 0.01);
    EXPECT_NEAR(output.at((std::size_t{2} * 999) + 1), -999.0 * 1.005, 0.01);
}

TEST(DriftResamplerTest, SpeedFollowsTheBufferDepthWithinLimits) {
    // On target (half a frame below it on average): unchanged.
    EXPECT_DOUBLE_EQ(playback_speed(2.5, 3.0), 1.0);
    // Too full: faster; too empty: slower.
    EXPECT_GT(playback_speed(4.0, 3.0), 1.0);
    EXPECT_LT(playback_speed(1.5, 3.0), 1.0);
    // Never beyond 0.5 %.
    EXPECT_DOUBLE_EQ(playback_speed(50.0, 3.0), 1.0 + k_max_speed_change);
    EXPECT_DOUBLE_EQ(playback_speed(0.0, 8.0), 1.0 - k_max_speed_change);
}

} // namespace
} // namespace viewport::client

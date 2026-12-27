#include "client/audio/drift_resampler.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <span>
#include <vector>

#include "protocol/constants.hpp"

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

TEST(DriftResamplerTest, HoldsBackLessThanAMillisecond) {
    // 1 ms is 48 pairs at 48 kHz.
    static_assert(k_resampler_half_taps < protocol::k_audio_sample_rate / 1000);
    DriftResampler resampler;
    resampler.push(ramp(0, 100));
    std::vector<float> output(std::size_t{2} * 200);
    EXPECT_EQ(resampler.pull(output, 1.0), 2U * (100U - k_resampler_half_taps));
}

/// A sine on the left and a cosine on the right.
[[nodiscard]] std::vector<float> tone(double hertz, std::size_t pairs) {
    std::vector<float> samples;
    for (std::size_t index = 0; index < pairs; ++index) {
        const double angle = 2.0 * std::numbers::pi * hertz * static_cast<double>(index)
                             / protocol::k_audio_sample_rate;
        samples.push_back(static_cast<float>(std::sin(angle)));
        samples.push_back(static_cast<float>(std::cos(angle)));
    }
    return samples;
}

/// The largest difference between a resampled tone and the tone computed at the same places,
/// after first moving the read position by `offset` pairs. 0.001 is 0.009 dB.
[[nodiscard]] double worst_error(double hertz, double speed, double offset) {
    constexpr std::size_t k_pairs = 9'600; // 200 ms
    DriftResampler resampler;
    resampler.push(tone(hertz, k_pairs));
    std::array<float, 2> first{};
    EXPECT_EQ(resampler.pull(first, 1.0 + offset), first.size());
    std::vector<float> output(std::size_t{2} * 9'000);
    EXPECT_EQ(resampler.pull(output, speed), output.size());
    double worst = 0.0;
    // The start reaches back into the silence before the first sample: skip it.
    for (std::size_t pair = 2 * k_resampler_half_taps; pair < output.size() / 2; ++pair) {
        const double place = 1.0 + offset + (static_cast<double>(pair) * speed);
        const double angle = 2.0 * std::numbers::pi * hertz * place / protocol::k_audio_sample_rate;
        worst = std::max({
            worst,
            std::abs(static_cast<double>(output.at(pair * 2)) - std::sin(angle)),
            std::abs(static_cast<double>(output.at((pair * 2) + 1)) - std::cos(angle)),
        });
    }
    return worst;
}

TEST(DriftResamplerTest, TrebleStaysFlatAtEverySpeedAndPosition) {
    constexpr double k_tolerance = 0.001;
    for (const double hertz : {1'000.0, 10'000.0, 15'000.0, 18'000.0}) {
        for (const double speed : {0.995, 0.998, 1.0, 1.0013, 1.005}) {
            for (const double offset : {0.0, 0.1, 0.25, 0.5, 0.7503, 0.999}) {
                EXPECT_LT(worst_error(hertz, speed, offset), k_tolerance)
                    << hertz << " Hz, speed " << speed << ", offset " << offset;
            }
        }
    }
}

TEST(DriftResamplerTest, TheOutputDoesNotShowWhereCallsBegan) {
    const std::vector<float> sound = tone(7'000.0, 4'800);
    DriftResampler whole;
    whole.push(sound);
    std::vector<float> expected(std::size_t{2} * 4'000);
    ASSERT_EQ(whole.pull(expected, 1.003), expected.size());

    DriftResampler pieces;
    std::vector<float> actual(expected.size());
    std::size_t pushed = 0;
    std::size_t pulled = 0;
    while (pulled < actual.size()) {
        const std::size_t wanted =
            std::min<std::size_t>(std::size_t{2} * 37, actual.size() - pulled);
        const std::size_t got = pieces.pull(std::span{actual}.subspan(pulled, wanted), 1.003);
        pulled += got;
        if (got < wanted) {
            const std::size_t count =
                std::min<std::size_t>(std::size_t{2} * 101, sound.size() - pushed);
            ASSERT_GT(count, 0U);
            pieces.push(std::span{sound}.subspan(pushed, count));
            pushed += count;
        }
    }
    EXPECT_EQ(actual, expected);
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

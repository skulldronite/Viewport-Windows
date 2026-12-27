#include "audio/opus_codec.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <cstddef>
#include <numbers>
#include <numeric>
#include <vector>

#include "protocol/constants.hpp"

namespace viewport::audio {
namespace {

constexpr double k_tone_hz = 440.0;
constexpr float k_amplitude = 0.5F;

/// Frame `index` of a continuous 440 Hz tone, the same on both channels.
[[nodiscard]] std::vector<float> tone_frame(std::size_t index) {
    std::vector<float> frame(k_frame_values);
    for (std::size_t sample = 0; sample < protocol::k_audio_frame_samples; ++sample) {
        const double time = static_cast<double>((index * protocol::k_audio_frame_samples) + sample)
                            / protocol::k_audio_sample_rate;
        const auto value =
            k_amplitude * static_cast<float>(std::sin(2.0 * std::numbers::pi * k_tone_hz * time));
        frame.at(sample * 2) = value;
        frame.at((sample * 2) + 1) = value;
    }
    return frame;
}

[[nodiscard]] double rms(const std::vector<float>& samples) {
    const double sum =
        std::accumulate(samples.begin(), samples.end(), 0.0, [](double total, float value) {
            return total + (static_cast<double>(value) * value);
        });
    return std::sqrt(sum / static_cast<double>(samples.size()));
}

TEST(OpusCodecTest, FramesHaveTheConstantBitrateSize) {
    auto encoder = AudioEncoder::create();
    ASSERT_TRUE(encoder.has_value()) << encoder.error().describe();
    // 256 kbps for 10 ms is 320 bytes.
    constexpr std::size_t k_expected = protocol::k_audio_bitrate_bps / 8 / 100;
    for (std::size_t index = 0; index < 5; ++index) {
        const auto encoded = encoder->encode(tone_frame(index));
        ASSERT_TRUE(encoded.has_value()) << encoded.error().describe();
        EXPECT_EQ(encoded->size(), k_expected);
    }
}

TEST(OpusCodecTest, ToneSurvivesTheRoundTrip) {
    auto encoder = AudioEncoder::create();
    auto decoder = AudioDecoder::create();
    ASSERT_TRUE(encoder.has_value() && decoder.has_value());
    std::vector<float> decoded(k_frame_values);
    for (std::size_t index = 0; index < 20; ++index) {
        const auto original = tone_frame(index);
        const auto encoded = encoder->encode(original);
        ASSERT_TRUE(encoded.has_value());
        ASSERT_TRUE(decoder->decode(*encoded, decoded).has_value());
        if (index >= 5) { // past the codec's start-up
            // Same loudness (a sine at 0.5 has an RMS of about 0.354).
            EXPECT_NEAR(rms(decoded), rms(original), 0.02) << index;
        }
    }
}

TEST(OpusCodecTest, ConcealmentFadesInsteadOfStopping) {
    auto encoder = AudioEncoder::create();
    auto decoder = AudioDecoder::create();
    ASSERT_TRUE(encoder.has_value() && decoder.has_value());
    std::vector<float> output(k_frame_values);
    for (std::size_t index = 0; index < 10; ++index) {
        const auto encoded = encoder->encode(tone_frame(index));
        ASSERT_TRUE(encoded.has_value());
        ASSERT_TRUE(decoder->decode(*encoded, output).has_value());
    }
    ASSERT_TRUE(decoder->conceal(output).has_value());
    EXPECT_GT(rms(output), 0.05); // still sounds like the tone, not silence
}

TEST(OpusCodecTest, RejectsWrongFrameLengths) {
    auto encoder = AudioEncoder::create();
    auto decoder = AudioDecoder::create();
    ASSERT_TRUE(encoder.has_value() && decoder.has_value());
    const std::vector<float> short_frame(k_frame_values - 2);
    EXPECT_FALSE(encoder->encode(short_frame).has_value());
    std::vector<float> short_output(k_frame_values - 2);
    EXPECT_FALSE(decoder->conceal(short_output).has_value());
}

TEST(OpusCodecTest, GarbageDoesNotDecodeIntoAFullFrame) {
    auto decoder = AudioDecoder::create();
    ASSERT_TRUE(decoder.has_value());
    // A TOC byte announcing a 20 ms frame: longer than ours, so it does not fit.
    const std::vector<std::byte> garbage{std::byte{0xFB}, std::byte{0x01}, std::byte{0x02}};
    std::vector<float> output(k_frame_values);
    EXPECT_FALSE(decoder->decode(garbage, output).has_value());
}

} // namespace
} // namespace viewport::audio

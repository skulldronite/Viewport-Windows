// The whole sound path without devices or network: tone -> host bursts and Opus -> audio
// packets (some dropped) -> jitter buffer -> Opus decoding -> drift resampler.

#include <gtest/gtest.h>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <vector>

#include "audio/opus_codec.hpp"
#include "client/audio/drift_resampler.hpp"
#include "client/audio/jitter_buffer.hpp"
#include "host/audio/audio_bursts.hpp"
#include "protocol/audio_packet.hpp"
#include "protocol/constants.hpp"

namespace viewport::client {
namespace {

constexpr double k_tone_hz = 1'000.0;
constexpr float k_amplitude = 0.5F;
constexpr std::size_t k_frames = 300; // 3 s

[[nodiscard]] std::vector<float> tone_frame(std::size_t index) {
    std::vector<float> frame(audio::k_frame_values);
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

/// Host side: every frame that AudioBursts sends, as Audio datagram payloads.
[[nodiscard]] std::vector<std::vector<std::byte>> host_packets() {
    auto encoder = audio::AudioEncoder::create().value();
    host::AudioBursts bursts;
    std::vector<std::byte> previous;
    std::vector<std::vector<std::byte>> payloads;
    for (std::size_t index = 0; index < k_frames; ++index) {
        const auto frame = tone_frame(index);
        const auto decision = bursts.on_frame(host::is_silent(frame));
        if (!decision.send) {
            continue;
        }
        const auto encoded = encoder.encode(frame).value();
        payloads.push_back(
            protocol::encode_audio_packet(
                protocol::AudioPacket{
                    .sequence = decision.sequence,
                    .burst = decision.burst,
                    .frame = encoded,
                    .previous = previous,
                }
            )
        );
        previous.assign(encoded.begin(), encoded.end());
    }
    return payloads;
}

TEST(AudioChainTest, ToneArrivesWholeDespiteSingleLostPackets) {
    const auto payloads = host_packets();
    ASSERT_EQ(payloads.size(), k_frames);

    JitterBuffer buffer;
    auto decoder = audio::AudioDecoder::create().value();
    DriftResampler resampler;
    std::vector<float> frame(audio::k_frame_values);
    std::vector<float> played;
    std::size_t delivered = 0;
    for (std::size_t tick = 0; tick < k_frames + 10; ++tick) {
        // One packet arrives every 10 ms; every 7th is lost on the way.
        if (delivered < payloads.size()) {
            if (delivered % 7 != 3) {
                buffer.push(protocol::decode_audio_packet(payloads.at(delivered)).value());
            }
            ++delivered;
        }
        const auto next = buffer.next();
        if (next.new_burst) {
            decoder.reset();
        }
        switch (next.kind) {
            case JitterBuffer::Kind::Frame:
                ASSERT_TRUE(decoder.decode(next.frame, frame).has_value());
                break;
            case JitterBuffer::Kind::Lost:
                ASSERT_TRUE(decoder.conceal(frame).has_value());
                break;
            case JitterBuffer::Kind::Silence:
                std::ranges::fill(frame, 0.0F);
                break;
        }
        resampler.push(frame);
        std::vector<float> output(audio::k_frame_values);
        output.resize(resampler.pull(output, 1.0));
        played.insert(played.end(), output.begin(), output.end());
    }

    EXPECT_EQ(buffer.counters().lost, 0U);      // every lost packet's copy arrived next
    EXPECT_EQ(buffer.counters().underruns, 0U); // steady arrival never runs dry
    // Playback started after 3 frames of buffering (30 ms), then played the tone throughout:
    // every later 10 ms stretch has the tone's loudness (RMS of a 0.5 sine: about 0.354).
    const std::size_t start = 10 * audio::k_frame_values;
    const std::size_t end = (k_frames - 10) * audio::k_frame_values;
    ASSERT_GT(played.size(), end);
    for (std::size_t offset = start; offset < end; offset += audio::k_frame_values) {
        double sum = 0.0;
        for (std::size_t index = offset; index < offset + audio::k_frame_values; ++index) {
            sum += static_cast<double>(played.at(index)) * played.at(index);
        }
        const double rms = std::sqrt(sum / static_cast<double>(audio::k_frame_values));
        ASSERT_NEAR(rms, 0.354, 0.03) << "at frame " << offset / audio::k_frame_values;
    }
}

} // namespace
} // namespace viewport::client

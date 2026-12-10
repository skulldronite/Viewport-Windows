// Plays the PC's sound on the laptop. Packets from the receiver thread go into a JitterBuffer;
// the player's own thread takes a frame every 10 ms, decodes it (or makes up a lost one), adjusts
// the speed against clock drift (DriftResampler) and feeds the output device (AudioOutput).
//
// The player outlives reconnections (like the picture), and follows changes of the laptop's
// default output device. Without any output device it keeps retrying every second. Every
// k_stats_interval it logs how the sound fared.

#pragma once

#include <chrono>
#include <memory>
#include <mutex>
#include <stop_token>
#include <thread>

#include "audio/opus_codec.hpp"
#include "client/audio/jitter_buffer.hpp"
#include "common/error.hpp"
#include "protocol/audio_packet.hpp"

namespace viewport::client {

class AudioPlayer {
public:
    static constexpr std::chrono::seconds k_stats_interval{10};

    [[nodiscard]] static Result<std::unique_ptr<AudioPlayer>> start();

    AudioPlayer(const AudioPlayer&) = delete;
    AudioPlayer& operator=(const AudioPlayer&) = delete;
    AudioPlayer(AudioPlayer&&) = delete;
    AudioPlayer& operator=(AudioPlayer&&) = delete;
    ~AudioPlayer();

    /// Queues a received packet. Safe from any thread; copies what it keeps.
    void push(const protocol::AudioPacket& packet);

private:
    class Playback;

    explicit AudioPlayer(audio::AudioDecoder decoder);

    void run(const std::stop_token& stop);

    std::mutex m_mutex; ///< Guards m_buffer (receiver and player threads).
    JitterBuffer m_buffer;
    audio::AudioDecoder m_decoder; ///< Player thread only.
    std::jthread m_thread;         ///< Last member: joined before the others are destroyed.
};

} // namespace viewport::client

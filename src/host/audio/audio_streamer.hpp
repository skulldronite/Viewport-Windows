// Sends the PC's sound: on its own thread it records the default output device (LoopbackCapture),
// cuts the sound into 10 ms frames, encodes them with Opus and hands each Audio datagram
// payload to a sink (which encrypts and sends it). Silence is not sent (AudioBursts).
//
// When Windows' default output device changes, or the device disappears, capture moves to the
// new default. With no output device at all it retries every second; video is not affected.

#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <stop_token>
#include <thread>
#include <vector>

#include "audio/opus_codec.hpp"
#include "common/error.hpp"
#include "host/audio/audio_bursts.hpp"

namespace viewport::host {

/// Receives each Audio datagram payload (protocol/audio_packet.hpp) on the audio thread.
using AudioSink = std::function<void(std::span<const std::byte>)>;

class AudioStreamer {
public:
    [[nodiscard]] static Result<std::unique_ptr<AudioStreamer>> start(AudioSink sink);

    AudioStreamer(const AudioStreamer&) = delete;
    AudioStreamer& operator=(const AudioStreamer&) = delete;
    AudioStreamer(AudioStreamer&&) = delete;
    AudioStreamer& operator=(AudioStreamer&&) = delete;
    ~AudioStreamer();

private:
    AudioStreamer(audio::AudioEncoder encoder, AudioSink sink);

    void run(const std::stop_token& stop);
    /// Encodes and sends one 10 ms frame if AudioBursts says so.
    void send_frame(std::span<const float> frame);

    std::vector<std::byte> m_previous; ///< The last frame sent in the current burst.
    AudioBursts m_bursts;

    audio::AudioEncoder m_encoder;
    AudioSink m_sink;
    std::jthread m_thread; ///< Last member: joined before the others are destroyed.
};

} // namespace viewport::host

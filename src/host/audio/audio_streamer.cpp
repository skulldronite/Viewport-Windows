#include "host/audio/audio_streamer.hpp"

#include <combaseapi.h>

#include <wil/resource.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <stop_token>
#include <thread>
#include <utility>
#include <vector>

#include "audio/endpoint.hpp"
#include "audio/opus_codec.hpp"
#include "common/clock.hpp"
#include "common/error.hpp"
#include "common/log.hpp"
#include "common/mmcss.hpp"
#include "common/timer_resolution.hpp"
#include "host/audio/loopback_capture.hpp"
#include "protocol/audio_packet.hpp"

namespace viewport::host {

namespace {

/// How often new sound is collected. Windows delivers it in 10 ms blocks; looking every 2 ms
/// adds at most 2 ms of delay.
constexpr std::chrono::milliseconds k_poll_interval{2};
/// Wait before trying again when no output device can be opened.
constexpr std::chrono::seconds k_retry_interval{1};

/// Sleeps for `duration` unless a stop is requested first.
void sleep_unless_stopped(std::chrono::milliseconds duration, const std::stop_token& stop) {
    constexpr std::chrono::milliseconds k_slice{50};
    const auto until = std::chrono::steady_clock::now() + duration;
    while (!stop.stop_requested() && std::chrono::steady_clock::now() < until) {
        std::this_thread::sleep_for(std::min(k_slice, duration));
    }
}

} // namespace

Result<std::unique_ptr<AudioStreamer>> AudioStreamer::start(AudioSink sink) {
    auto encoder = audio::AudioEncoder::create();
    if (!encoder) {
        return std::unexpected{std::move(encoder.error())};
    }
    return std::unique_ptr<AudioStreamer>{new AudioStreamer{std::move(*encoder), std::move(sink)}};
}

AudioStreamer::AudioStreamer(audio::AudioEncoder encoder, AudioSink sink)
    : m_encoder{std::move(encoder)},
      m_sink{std::move(sink)},
      m_thread{[this](const std::stop_token& stop) { run(stop); }} {}

AudioStreamer::~AudioStreamer() = default;

void AudioStreamer::run(const std::stop_token& stop) {
    const auto com = wil::CoInitializeEx_failfast(COINIT_MULTITHREADED);
    const MmcssScope priority{L"Pro Audio"};
    const TimerResolutionScope timer;

    auto watcher = audio::DefaultDeviceWatcher::start();
    if (!watcher) {
        log::warning("audio device changes will not be followed: {}", watcher.error().describe());
    }
    std::optional<LoopbackCapture> capture;
    std::vector<float> pending;
    bool reported_failure = false;
    while (!stop.stop_requested()) {
        if (capture && watcher && (*watcher)->take_change()) {
            log::info("default audio output changed; capturing the new one");
            capture.reset();
        }
        if (!capture) {
            auto opened = LoopbackCapture::open();
            if (!opened) {
                if (!std::exchange(reported_failure, true)) {
                    log::warning("audio capture unavailable: {}", opened.error().describe());
                }
                sleep_unless_stopped(k_retry_interval, stop);
                continue;
            }
            log::info("audio capture started");
            reported_failure = false;
            capture.emplace(std::move(*opened));
            pending.clear();
        }
        if (auto read = capture->read(pending); !read) {
            log::warning("audio capture lost: {}", read.error().describe());
            capture.reset();
            continue;
        }
        std::size_t used = 0;
        while (pending.size() - used >= audio::k_frame_values) {
            send_frame(std::span{pending}.subspan(used, audio::k_frame_values));
            used += audio::k_frame_values;
        }
        pending.erase(pending.begin(), pending.begin() + static_cast<std::ptrdiff_t>(used));
        std::this_thread::sleep_for(k_poll_interval);
    }
    log::info("audio capture stopped");
}

void AudioStreamer::send_frame(std::span<const float> frame) {
    const auto decision = m_bursts.on_frame(is_silent(frame));
    if (!decision.send) {
        m_previous.clear();
        return;
    }
    if (decision.new_burst) {
        m_encoder.reset();
        m_previous.clear();
    }
    const auto encoded = m_encoder.encode(frame);
    if (!encoded) {
        log::error("audio not encoded: {}", encoded.error().describe());
        m_previous.clear();
        return;
    }
    const protocol::AudioPacket packet{
        .sequence = decision.sequence,
        .burst = decision.burst,
        .capture_time_us = monotonic_microseconds(),
        .frame = *encoded,
        .previous = m_previous,
    };
    m_sink(protocol::encode_audio_packet(packet));
    m_previous.assign(encoded->begin(), encoded->end());
}

} // namespace viewport::host

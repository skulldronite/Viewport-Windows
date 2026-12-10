#include "client/audio/audio_player.hpp"

#include <windows.h>

#include <combaseapi.h>

#include <wil/resource.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <stop_token>
#include <thread>
#include <utility>
#include <vector>

#include "audio/endpoint.hpp"
#include "audio/opus_codec.hpp"
#include "client/audio/audio_output.hpp"
#include "client/audio/drift_resampler.hpp"
#include "client/audio/jitter_buffer.hpp"
#include "common/error.hpp"
#include "common/log.hpp"
#include "common/mmcss.hpp"
#include "protocol/audio_packet.hpp"
#include "protocol/constants.hpp"

namespace viewport::client {

namespace {

using Clock = std::chrono::steady_clock;

constexpr std::chrono::seconds k_retry_interval{1};
constexpr DWORD k_wait_ms = 100;
/// Weight of each new depth reading in the running average: about one second of memory.
constexpr double k_depth_smoothing = 0.01;
constexpr double k_refill_step = 0.5;

void sleep_unless_stopped(std::chrono::milliseconds duration, const std::stop_token& stop) {
    constexpr std::chrono::milliseconds k_slice{50};
    const auto until = Clock::now() + duration;
    while (!stop.stop_requested() && Clock::now() < until) {
        std::this_thread::sleep_for(k_slice);
    }
}

} // namespace

/// The player thread's state: turns jitter-buffer frames into a continuous stream of samples.
class AudioPlayer::Playback {
public:
    Playback(std::mutex& mutex, JitterBuffer& buffer, audio::AudioDecoder& decoder) noexcept
        : m_mutex{&mutex}, m_buffer{&buffer}, m_decoder{&decoder} {}

    /// Fills `output` completely (with silence where there is no sound).
    void fill(std::span<float> output) {
        std::size_t produced = 0;
        while (produced < output.size()) {
            produced += m_resampler.pull(output.subspan(produced), m_speed);
            if (produced < output.size()) {
                produce_frame();
            }
        }
    }

    [[nodiscard]] double speed() const noexcept { return m_speed; }

private:
    void produce_frame() {
        JitterBuffer::Next next;
        std::size_t depth = 0;
        std::size_t target = 0;
        bool playing = false;
        {
            const std::scoped_lock lock{*m_mutex};
            // next.frame points into the buffer, which only this thread's next() changes.
            next = m_buffer->next();
            depth = m_buffer->depth();
            target = m_buffer->target();
            playing = m_buffer->playing();
        }
        if (next.new_burst) {
            m_decoder->reset();
        }
        Status decoded{};
        switch (next.kind) {
            case JitterBuffer::Kind::Frame:
                decoded = m_decoder->decode(next.frame, m_frame);
                if (!decoded) {
                    decoded = m_decoder->conceal(m_frame);
                }
                break;
            case JitterBuffer::Kind::Lost:
                decoded = m_decoder->conceal(m_frame);
                break;
            case JitterBuffer::Kind::Silence:
                m_frame.fill(0.0F);
                break;
        }
        if (!decoded) {
            m_frame.fill(0.0F);
        }
        m_resampler.push(m_frame);

        const auto goal = static_cast<double>(target);
        if (playing) {
            m_depth += (static_cast<double>(depth) - m_depth) * k_depth_smoothing;
            m_speed = playback_speed(m_depth, goal);
        } else {
            m_depth = goal - k_refill_step;
            m_speed = 1.0;
        }
    }

    std::mutex* m_mutex;
    JitterBuffer* m_buffer;
    audio::AudioDecoder* m_decoder;
    DriftResampler m_resampler;
    std::array<float, audio::k_frame_values> m_frame{};
    double m_depth = 0.0; ///< Running average of the jitter buffer's depth, in frames.
    double m_speed = 1.0;
};

Result<std::unique_ptr<AudioPlayer>> AudioPlayer::start() {
    auto decoder = audio::AudioDecoder::create();
    if (!decoder) {
        return std::unexpected{std::move(decoder.error())};
    }
    return std::unique_ptr<AudioPlayer>{new AudioPlayer{std::move(*decoder)}};
}

AudioPlayer::AudioPlayer(audio::AudioDecoder decoder)
    : m_decoder{std::move(decoder)}, m_thread{[this](const std::stop_token& stop) { run(stop); }} {}

AudioPlayer::~AudioPlayer() = default;

void AudioPlayer::push(const protocol::AudioPacket& packet) {
    const std::scoped_lock lock{m_mutex};
    m_buffer.push(packet);
}

void AudioPlayer::run(const std::stop_token& stop) {
    const auto com = wil::CoInitializeEx_failfast(COINIT_MULTITHREADED);
    const MmcssScope priority{L"Pro Audio"};

    auto watcher = audio::DefaultDeviceWatcher::start();
    if (!watcher) {
        log::warning("audio device changes will not be followed: {}", watcher.error().describe());
    }
    Playback playback{m_mutex, m_buffer, m_decoder};
    std::optional<AudioOutput> output;
    std::vector<float> samples;
    bool reported_failure = false;
    JitterBuffer::Counters reported{};
    auto next_report = Clock::now() + k_stats_interval;
    while (!stop.stop_requested()) {
        if (output && watcher && (*watcher)->take_change()) {
            log::info("default audio output changed; playing on the new one");
            output.reset();
        }
        if (!output) {
            auto opened = AudioOutput::open();
            if (!opened) {
                if (!std::exchange(reported_failure, true)) {
                    log::warning("audio output unavailable: {}", opened.error().describe());
                }
                sleep_unless_stopped(k_retry_interval, stop);
                continue;
            }
            reported_failure = false;
            output.emplace(std::move(*opened));
        }
        WaitForSingleObject(output->event(), k_wait_ms);
        const auto room = output->writable();
        if (!room) {
            log::warning("audio output lost: {}", room.error().describe());
            output.reset();
            continue;
        }
        samples.resize(std::size_t{*room} * protocol::k_audio_channels);
        playback.fill(samples);
        if (auto written = output->write(samples); !written) {
            log::warning("audio output lost: {}", written.error().describe());
            output.reset();
            continue;
        }

        if (Clock::now() >= next_report) {
            next_report = Clock::now() + k_stats_interval;
            JitterBuffer::Counters now{};
            std::size_t target = 0;
            {
                const std::scoped_lock lock{m_mutex};
                now = m_buffer.counters();
                target = m_buffer.target();
            }
            if (now.played != reported.played) {
                log::info(
                    "audio: {} frames played, {} lost, {} late, {} underruns; buffer {} ms, "
                    "speed {:+.2f} %",
                    now.played - reported.played,
                    now.lost - reported.lost,
                    now.late - reported.late,
                    now.underruns - reported.underruns,
                    target * 10,
                    (playback.speed() - 1.0) * 100.0
                );
            }
            reported = now;
        }
    }
}

} // namespace viewport::client

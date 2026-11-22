#include "host/video/video_streamer.hpp"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <future>
#include <memory>
#include <optional>
#include <stop_token>
#include <thread>
#include <utility>

#include "common/clock.hpp"
#include "common/error.hpp"
#include "common/log.hpp"
#include "common/mmcss.hpp"
#include "common/timer_resolution.hpp"
#include "host/broker/stream_config.hpp"
#include "host/video/desktop_duplicator.hpp"
#include "host/video/frame_pacer.hpp"
#include "host/video/gpu_device.hpp"
#include "host/video/input_activity.hpp"
#include "host/video/nv12_converter.hpp"
#include "host/video/nvenc_encoder.hpp"
#include "host/video/nvenc_library.hpp"
#include "host/video/send_statistics.hpp"

namespace viewport::host {

namespace {

using Clock = std::chrono::steady_clock;

/// Longest single wait, so stop requests and keyframe requests are noticed promptly.
constexpr std::chrono::milliseconds k_idle_wait{50};
/// Pause between attempts to re-establish lost desktop capture.
constexpr std::chrono::milliseconds k_recapture_delay{200};

/// How long to wait for a desktop change before the next frame may start (rounded up, so the
/// wait never ends just before the slot).
[[nodiscard]] std::chrono::milliseconds until_ready(const FramePacer& pacer) {
    const auto left = std::chrono::ceil<std::chrono::milliseconds>(pacer.wait(Clock::now()));
    return std::clamp(left, std::chrono::milliseconds{0}, k_idle_wait);
}

/// Diagnostics about input: events injected, and how long the desktop took to change after the
/// latest one. Lives on the streamer thread; `input` may be null (no injector).
class InputTimer {
public:
    /// Reactions at least this slow are logged one by one.
    static constexpr std::uint64_t k_slow_response_us = 100'000;

    explicit InputTimer(const InputActivity* input) noexcept : m_input{input} {}

    /// Adds the events injected since the last call to `statistics`.
    void count_events(SendStatistics& statistics) noexcept {
        if (m_input == nullptr) {
            return;
        }
        const std::uint64_t events = m_input->events.load(std::memory_order_relaxed);
        statistics.on_input_events(events - m_events_seen);
        m_events_seen = events;
    }

    /// The desktop changed at `shown_us`: if this is the first change after an input, records
    /// how long it took.
    void on_change(SendStatistics& statistics, std::uint64_t shown_us) noexcept {
        if (m_input == nullptr) {
            return;
        }
        const std::uint64_t input_us = m_input->last_injected_us.load(std::memory_order_relaxed);
        if (input_us > m_input_seen_us && shown_us >= input_us) {
            const std::uint64_t response_us = shown_us - input_us;
            statistics.on_input_response(response_us);
            m_input_seen_us = input_us;
            if (response_us >= k_slow_response_us) {
                constexpr std::uint64_t k_us_per_ms = 1000;
                log::info(
                    "slow reaction: the desktop changed {} ms after an input",
                    response_us / k_us_per_ms
                );
            }
        }
    }

private:
    const InputActivity* m_input;
    std::uint64_t m_input_seen_us = 0; ///< Latest injection already matched to a change.
    std::uint64_t m_events_seen = 0;   ///< Injected events already counted.
};

} // namespace

/// Everything that lives on the streamer thread (D3D11 contexts are not thread-safe).
class VideoStreamer::Pipeline {
public:
    [[nodiscard]] static Result<Pipeline> create(const protocol::StreamStarted& stream) {
        auto library = NvencLibrary::load();
        if (!library) {
            return std::unexpected{std::move(library.error())};
        }
        auto gpu = create_device_for_primary_output();
        if (!gpu) {
            return std::unexpected{std::move(gpu.error())};
        }
        Pipeline pipeline{stream, std::move(*library), std::move(*gpu)};
        if (auto built = pipeline.rebuild(); !built) {
            return std::unexpected{std::move(built.error())};
        }
        return pipeline;
    }

    /// (Re)creates capture, conversion and encoding, e.g. after capture access was lost.
    [[nodiscard]] Status rebuild() {
        m_encoder.reset();
        m_converter.reset();
        m_duplicator.reset();
        auto duplicator = DesktopDuplicator::create(m_gpu);
        if (!duplicator) {
            return std::unexpected{std::move(duplicator.error())};
        }
        const SourceSize target{.width = m_stream.width, .height = m_stream.height};
        auto converter = Nv12Converter::create(m_gpu, duplicator->size(), target);
        if (!converter) {
            return std::unexpected{std::move(converter.error())};
        }
        const EncoderSettings settings{
            .codec = m_stream.codec,
            .width = m_stream.width,
            .height = m_stream.height,
            .frame_rate = m_stream.frame_rate,
            .bitrate_kbps = m_stream.bitrate_kbps,
        };
        auto encoder = NvencEncoder::create(m_library, m_gpu, settings, *converter->output());
        if (!encoder) {
            return std::unexpected{std::move(encoder.error())};
        }
        m_duplicator.emplace(std::move(*duplicator));
        m_converter.emplace(std::move(*converter));
        m_encoder = std::move(*encoder);
        m_has_image = false;
        return {};
    }

    /// Waits up to `timeout` for a desktop change. ErrorKind::Closed: rebuild needed (also
    /// when a previous rebuild failed and there is no capture at all).
    [[nodiscard]] Result<bool> capture(std::chrono::milliseconds timeout) {
        if (!m_duplicator) {
            return make_unexpected(ErrorKind::Closed, "desktop capture is not running");
        }
        auto acquired = m_duplicator->acquire(timeout);
        if (acquired && *acquired) {
            m_has_image = true;
        }
        return acquired;
    }

    [[nodiscard]] bool has_image() const noexcept { return m_has_image; }

    [[nodiscard]] std::uint64_t image_age_us() const noexcept {
        return m_duplicator ? m_duplicator->image_age_us() : 0;
    }

    [[nodiscard]] PointerUpdate take_pointer_update() noexcept {
        return m_duplicator ? m_duplicator->take_pointer_update() : PointerUpdate{};
    }

    [[nodiscard]] Result<EncodedFrame> encode(bool keyframe) {
        if (!m_duplicator || !m_converter || !m_encoder) {
            return make_unexpected(ErrorKind::Closed, "the video pipeline is not running");
        }
        if (auto converted = m_converter->convert(*m_duplicator->image()); !converted) {
            return std::unexpected{std::move(converted.error())};
        }
        return m_encoder->encode(keyframe);
    }

private:
    Pipeline(
        const protocol::StreamStarted& stream,
        std::shared_ptr<const NvencLibrary> library,
        GpuDevice gpu
    )
        : m_stream{stream}, m_library{std::move(library)}, m_gpu{std::move(gpu)} {}

    protocol::StreamStarted m_stream;
    std::shared_ptr<const NvencLibrary> m_library;
    GpuDevice m_gpu;
    std::optional<DesktopDuplicator> m_duplicator;
    std::optional<Nv12Converter> m_converter;
    std::unique_ptr<NvencEncoder> m_encoder;
    bool m_has_image = false;
};

VideoStreamer::VideoStreamer(
    const protocol::StreamStarted& stream,
    FrameSink sink,
    PointerSink pointer_sink,
    const InputActivity* input
)
    : m_stream{stream},
      m_sink{std::move(sink)},
      m_pointer_sink{std::move(pointer_sink)},
      m_input{input} {}

Result<std::unique_ptr<VideoStreamer>> VideoStreamer::start(
    const protocol::StreamStarted& stream,
    FrameSink sink,
    PointerSink pointer_sink,
    const InputActivity* input
) {
    if (stream.frame_rate == 0 || !sink) {
        return make_unexpected(ErrorKind::InvalidArgument, "invalid stream or sink");
    }
    // Private constructor, so std::make_unique cannot be used.
    std::unique_ptr<VideoStreamer> streamer{
        new VideoStreamer{stream, std::move(sink), std::move(pointer_sink), input}
    };
    std::promise<Status> started;
    auto outcome = started.get_future();
    streamer->m_thread = std::jthread{
        [raw = streamer.get(), &started](const std::stop_token& stop) {
            raw->run(stop, [&started](Status status) { started.set_value(std::move(status)); });
        },
    };
    if (auto status = outcome.get(); !status) {
        return std::unexpected{std::move(status.error())};
    }
    return streamer;
}

VideoStreamer::~VideoStreamer() {
    m_thread.request_stop();
    if (m_thread.joinable()) {
        m_thread.join();
    }
}

void VideoStreamer::run(const std::stop_token& stop, const std::function<void(Status)>& started) {
    // Tell the scheduler this is time-critical media work (MMCSS "Capture" profile).
    const MmcssScope priority{L"Capture"};
    const TimerResolutionScope timer_resolution;
    if (!timer_resolution.active()) {
        log::warning("the 1 ms timer resolution is unavailable; frame pacing may be uneven");
    }

    auto pipeline = Pipeline::create(m_stream);
    if (!pipeline) {
        log::error("video pipeline failed to start: {}", pipeline.error().describe());
        started(std::unexpected{pipeline.error()});
    } else {
        started({});
        stream_loop(*pipeline, stop);
    }
}

void VideoStreamer::stream_loop(Pipeline& pipeline, const std::stop_token& stop) {
    const auto interval =
        std::chrono::duration_cast<Clock::duration>(std::chrono::seconds{1}) / m_stream.frame_rate;
    FramePacer pacer{interval};
    bool image_pending = false;
    std::uint64_t image_time_us = 0; // when the latest desktop image arrived
    std::uint32_t frame_number = 0;
    SendStatistics statistics{monotonic_microseconds()};
    InputTimer input_timer{m_input};

    while (!stop.stop_requested()) {
        input_timer.count_events(statistics);
        if (auto report = statistics.report_if_due(monotonic_microseconds())) {
            log::info("stream stats: {}", *report);
        }
        const auto wait = image_pending ? until_ready(pacer) : k_idle_wait;
        auto captured = pipeline.capture(wait);
        if (!captured) {
            log::info("desktop capture lost ({}); rebuilding", captured.error().describe());
            std::this_thread::sleep_for(k_recapture_delay);
            if (auto rebuilt = pipeline.rebuild(); !rebuilt) {
                log::debug("capture not yet available: {}", rebuilt.error().describe());
            }
            m_keyframe_requested.store(true, std::memory_order_release);
            image_pending = false;
            continue;
        }
        if (const auto pointer = pipeline.take_pointer_update();
            !pointer.empty() && m_pointer_sink) {
            m_pointer_sink(pointer);
        }
        if (*captured) {
            image_time_us = monotonic_microseconds();
            const std::uint64_t age_us = pipeline.image_age_us();
            statistics.on_image_captured(age_us, image_pending);
            image_pending = true;
            input_timer.on_change(statistics, image_time_us - std::min(age_us, image_time_us));
        }

        const bool keyframe = m_keyframe_requested.load(std::memory_order_acquire);
        const bool wanted = image_pending || keyframe;
        const auto frame_start = Clock::now();
        if (!wanted || !pipeline.has_image() || !pacer.ready(frame_start)) {
            continue;
        }
        m_keyframe_requested.store(false, std::memory_order_release);
        pacer.on_frame(frame_start);

        const std::uint64_t encode_started = monotonic_microseconds();
        // Time from capture to encoding (0 for a keyframe of an unchanged desktop).
        const std::uint64_t slot_wait_us =
            encode_started
            - std::min(image_pending ? image_time_us : encode_started, encode_started);
        auto encoded = pipeline.encode(keyframe);
        if (!encoded) {
            log::error("encoding failed: {}", encoded.error().describe());
            m_keyframe_requested.store(true, std::memory_order_release);
            continue;
        }
        const protocol::FrameInfo info{
            .frame_number = frame_number++,
            // A keyframe for an unchanged desktop carries the time it is sent.
            .capture_time_us = image_pending ? image_time_us : encode_started,
            .encode_duration_us =
                static_cast<std::uint32_t>(monotonic_microseconds() - encode_started),
            .keyframe = encoded->keyframe,
        };
        const std::uint64_t send_started = monotonic_microseconds();
        m_sink(info, encoded->data);
        statistics.on_frame_timing(slot_wait_us, monotonic_microseconds() - send_started);
        m_frames_sent.fetch_add(1, std::memory_order_relaxed);
        statistics.on_frame_sent(
            monotonic_microseconds(), info.encode_duration_us, encoded->data.size(), info.keyframe
        );
        image_pending = false;
    }
}

} // namespace viewport::host

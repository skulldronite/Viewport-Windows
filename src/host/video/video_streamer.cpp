#include "host/video/video_streamer.hpp"

#include <windows.h>

#include <algorithm>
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
#include "host/system/input_desktop.hpp"
#include "host/video/desktop_duplicator.hpp"
#include "host/video/encoder_choice.hpp"
#include "host/video/frame_bridge.hpp"
#include "host/video/frame_pacer.hpp"
#include "host/video/gpu_device.hpp"
#include "host/video/nv12_converter.hpp"
#include "host/video/send_statistics.hpp"
#include "host/video/video_encoder.hpp"
#include "protocol/full_colour.hpp"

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

} // namespace

/// Everything that lives on the streamer thread (D3D11 contexts are not thread-safe).
class VideoStreamer::Pipeline {
public:
    /// Opens the capturing chip, finds an encoder and a codec both sides support, and starts.
    [[nodiscard]] static Result<Pipeline>
    create(const protocol::StreamRequest& request, SourceSize source) {
        auto capture = create_device_for_primary_output();
        if (!capture) {
            return std::unexpected{std::move(capture.error())};
        }
        auto route = find_route(*capture, [&request](EncoderSupport support) {
            return choose_codec(request, support);
        });
        if (!route) {
            return std::unexpected{std::move(route.error())};
        }
        Pipeline pipeline{
            choose_stream(request, source, route->codec),
            std::move(*capture),
            std::move(route->other),
            request.encoder_effort,
        };
        if (auto built = pipeline.build(); !built) {
            return std::unexpected{std::move(built.error())};
        }
        return pipeline;
    }

    [[nodiscard]] const protocol::StreamStarted& stream() const noexcept { return m_stream; }

    /// Recreates capture, conversion and encoding after capture access was lost. If another
    /// chip now drives the primary monitor (an Optimus laptop switching), capture moves to it
    /// and the encoder is chosen again for the stream's codec.
    [[nodiscard]] Status rebuild() {
        m_encoder.reset();
        m_bridge.reset();
        m_converter.reset();
        m_duplicator.reset();
        auto primary = find_primary_output();
        if (!primary) {
            return std::unexpected{std::move(primary.error())};
        }
        if (!same_luid(primary->luid, m_capture.luid)) {
            auto moved = create_device_on(*primary->adapter);
            if (!moved) {
                return std::unexpected{std::move(moved.error())};
            }
            log::info("the primary monitor moved to {}", moved->adapter_name);
            const protocol::Codec codec = m_stream.codec;
            auto route = find_route(*moved, [codec](EncoderSupport support) {
                return support.supports(codec) ? std::optional{codec} : std::nullopt;
            });
            if (!route) {
                return std::unexpected{std::move(route.error())};
            }
            m_capture = std::move(*moved);
            m_other = std::move(route->other);
        }
        m_capture.output = std::move(primary->output); // the monitor may have changed too
        return build();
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

    [[nodiscard]] std::uint32_t presented_frames() const noexcept {
        return m_duplicator ? m_duplicator->presented_frames() : 0;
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
        if (m_bridge) {
            if (auto copied = m_bridge->copy(); !copied) {
                return std::unexpected{std::move(copied.error())};
            }
        }
        return m_encoder->encode(keyframe);
    }

private:
    Pipeline(
        protocol::StreamStarted stream,
        GpuDevice capture,
        std::optional<GpuDevice> other,
        std::uint8_t effort
    )
        : m_stream{std::move(stream)},
          m_capture{std::move(capture)},
          m_other{std::move(other)},
          m_effort{effort} {}

    /// Creates capture, conversion, the bridge to another chip (if any) and the encoder.
    [[nodiscard]] Status build() {
        auto duplicator = DesktopDuplicator::create(m_capture);
        if (!duplicator) {
            return std::unexpected{std::move(duplicator.error())};
        }
        const SourceSize target{.width = m_stream.width, .height = m_stream.height};
        auto converter = Nv12Converter::create(
            m_capture, duplicator->size(), target, duplicator->rotation(), m_stream.full_colour
        );
        if (!converter) {
            return std::unexpected{std::move(converter.error())};
        }
        ID3D11Texture2D* input = converter->output();
        std::optional<FrameBridge> bridge;
        if (m_other) {
            auto made = FrameBridge::create(m_capture, *m_other, *input);
            if (!made) {
                return std::unexpected{std::move(made.error())};
            }
            bridge.emplace(std::move(*made));
            input = bridge->output();
        }
        const EncoderSettings settings{
            .codec = m_stream.codec,
            .width = m_stream.width,
            .height = static_cast<std::uint16_t>(
                m_stream.full_colour ? protocol::full_colour_coded_height(m_stream.height)
                                     : m_stream.height
            ),
            .frame_rate = m_stream.frame_rate,
            .bitrate_kbps = m_stream.bitrate_kbps,
            .effort = m_effort,
        };
        auto encoder = create_encoder(m_other ? *m_other : m_capture, settings, *input);
        if (!encoder) {
            return std::unexpected{std::move(encoder.error())};
        }
        m_duplicator.emplace(std::move(*duplicator));
        m_converter.emplace(std::move(*converter));
        m_bridge = std::move(bridge);
        m_encoder = std::move(*encoder);
        m_has_image = false;
        return {};
    }

    protocol::StreamStarted m_stream;
    GpuDevice m_capture;
    std::optional<GpuDevice> m_other; ///< The encoding chip, when not the capturing one.
    std::optional<DesktopDuplicator> m_duplicator;
    std::optional<Nv12Converter> m_converter;
    std::optional<FrameBridge> m_bridge;
    std::unique_ptr<VideoEncoder> m_encoder;
    bool m_has_image = false;
    std::uint8_t m_effort; ///< The client's encoder effort, kept for rebuilds.
};

VideoStreamer::VideoStreamer(
    const protocol::StreamRequest& request,
    SourceSize source,
    FrameSink sink,
    PointerSink pointer_sink
)
    : m_request{request},
      m_source{source},
      m_sink{std::move(sink)},
      m_pointer_sink{std::move(pointer_sink)} {}

Result<std::unique_ptr<VideoStreamer>> VideoStreamer::start(
    const protocol::StreamRequest& request,
    SourceSize source,
    FrameSink sink,
    PointerSink pointer_sink
) {
    if (request.frame_rate == 0 || !sink) {
        return make_unexpected(ErrorKind::InvalidArgument, "invalid stream request or sink");
    }
    // Private constructor, so std::make_unique cannot be used.
    std::unique_ptr<VideoStreamer> streamer{
        new VideoStreamer{request, source, std::move(sink), std::move(pointer_sink)}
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

    follow_input_desktop(); // capture only sees the desktop this thread is on
    auto pipeline = Pipeline::create(m_request, m_source);
    if (!pipeline) {
        log::error("video pipeline failed to start: {}", pipeline.error().describe());
        started(std::unexpected{pipeline.error()});
    } else {
        m_stream = pipeline->stream(); // read by start() once `started` has run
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

    while (!stop.stop_requested()) {
        if (auto report = statistics.report_if_due(monotonic_microseconds())) {
            log::info("stream stats: {}", *report);
        }
        const auto wait = image_pending ? until_ready(pacer) : k_idle_wait;
        auto captured = pipeline.capture(wait);
        if (!captured) {
            log::info("desktop capture lost ({}); rebuilding", captured.error().describe());
            std::this_thread::sleep_for(k_recapture_delay);
            follow_input_desktop(); // usually lost because Windows switched desktops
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
            statistics.on_image_captured(pipeline.presented_frames(), image_pending);
            image_time_us = monotonic_microseconds();
            image_pending = true;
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
        m_sink(info, encoded->data);
        m_frames_sent.fetch_add(1, std::memory_order_relaxed);
        statistics.on_frame_sent(
            monotonic_microseconds(), info.encode_duration_us, encoded->data.size(), info.keyframe
        );
        image_pending = false;
    }
}

} // namespace viewport::host

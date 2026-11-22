#include "client/video/video_pipeline.hpp"

#include <windows.h>

#include <chrono>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <optional>
#include <stop_token>
#include <utility>

#include "client/video/diagnostics.hpp"
#include "client/video/keyframe_gate.hpp"
#include "client/video/stream_statistics.hpp"
#include "client/video/video_decoder.hpp"
#include "client/video/video_device.hpp"
#include "client/video/video_renderer.hpp"
#include "common/clock.hpp"
#include "common/error.hpp"
#include "common/log.hpp"
#include "common/mmcss.hpp"
#include "protocol/video_framing.hpp"

namespace viewport::client {

namespace {

using Clock = std::chrono::steady_clock;

/// Longest idle wait, so stop and resize requests are noticed promptly.
constexpr std::chrono::milliseconds k_idle_wait{100};
/// Longest wait for the swap chain; one refresh at 60 Hz is about 17 ms.
constexpr std::chrono::milliseconds k_present_wait{100};
/// A picture with no newer one after this long is presented once more (about one refresh at
/// 60 Hz): some old drivers only show a presented frame once the next one is presented.
constexpr std::chrono::milliseconds k_repeat_after{17};
#ifdef VIEWPORT_DEBUG_SOFTWARE_DECODE
/// Debugging build (see VIEWPORT_DEBUG_SOFTWARE_DECODE): decode on the CPU.
constexpr DecoderKind k_decoder_kind = DecoderKind::Software;
#else
constexpr DecoderKind k_decoder_kind = DecoderKind::Hardware;
#endif
constexpr unsigned k_size_shift = 32;
constexpr std::uint64_t k_size_mask = 0xFFFF'FFFFU;

} // namespace

VideoPipeline::VideoPipeline(
    std::unique_ptr<VideoDecoder> decoder,
    std::unique_ptr<VideoRenderer> renderer,
    KeyframeRequest request,
    StreamStatistics* statistics,
    Diagnostics* diagnostics
)
    : m_decoder{std::move(decoder)},
      m_renderer{std::move(renderer)},
      m_request_keyframe{std::move(request)},
      m_statistics{statistics},
      m_diagnostics{diagnostics} {}

Result<std::unique_ptr<VideoPipeline>> VideoPipeline::start(
    const VideoDevice& device,
    HWND window,
    protocol::Codec codec,
    KeyframeRequest request_keyframe,
    StreamStatistics* statistics,
    Diagnostics* diagnostics
) {
    auto decoder = VideoDecoder::create(codec, device, k_decoder_kind);
    if (!decoder) {
        return std::unexpected{std::move(decoder.error())};
    }
    auto renderer = VideoRenderer::create(device, window);
    if (!renderer) {
        return std::unexpected{std::move(renderer.error())};
    }
    // Private constructor, so std::make_unique cannot be used.
    std::unique_ptr<VideoPipeline> pipeline{new VideoPipeline{
        std::move(*decoder),
        std::move(*renderer),
        std::move(request_keyframe),
        statistics,
        diagnostics,
    }};
    pipeline->m_thread =
        std::jthread{[raw = pipeline.get()](const std::stop_token& stop) { raw->run(stop); }};
    return pipeline;
}

VideoPipeline::~VideoPipeline() {
    m_thread.request_stop();
    m_wake.notify_all();
    if (m_thread.joinable()) {
        m_thread.join();
    }
}

void VideoPipeline::submit(protocol::AssembledFrame frame) {
    {
        const std::scoped_lock lock{m_mutex};
        m_queue.push_back(std::move(frame));
    }
    m_wake.notify_one();
}

void VideoPipeline::resize(UINT width, UINT height) noexcept {
    m_pending_size.store(
        (std::uint64_t{width} << k_size_shift) | height, std::memory_order_release
    );
    m_wake.notify_one();
}

void VideoPipeline::run(const std::stop_token& stop) {
    const MmcssScope priority{L"Playback"};
    KeyframeGate gate;
    std::deque<protocol::AssembledFrame> batch;
    bool repeat_due = false; // the latest picture has been presented only once
    while (!stop.stop_requested()) {
        {
            std::unique_lock lock{m_mutex};
            m_wake.wait_for(lock, stop, repeat_due ? k_repeat_after : k_idle_wait, [this] {
                return !m_queue.empty() || m_pending_size.load(std::memory_order_acquire) != 0;
            });
            batch.swap(m_queue);
        }
        if (const auto size = m_pending_size.exchange(0, std::memory_order_acq_rel); size != 0) {
            const auto width = static_cast<UINT>(size >> k_size_shift);
            const auto height = static_cast<UINT>(size & k_size_mask);
            if (auto resized = m_renderer->resize(width, height); !resized) {
                log::warning("resize failed: {}", resized.error().describe());
            }
        }
        if (batch.size() > k_max_backlog) {
            log::warning("decoder fell {} frames behind; waiting for a keyframe", batch.size());
            record([&batch](StreamStatistics& stats) { stats.on_frames_discarded(batch.size()); });
            batch.clear();
            gate.on_decode_error();
        }

        if (batch.empty()) {
            if (repeat_due) {
                repeat_due = false;
                repeat_last(); // no newer frame within a refresh: push this one out
            }
            continue;
        }

        const auto latest = decode_batch(gate, batch);
        batch.clear();
        if (latest) {
            show(*latest);
            repeat_due = true;
        }
    }
}

void VideoPipeline::repeat_last() {
    if (!m_renderer->wait_until_ready(k_present_wait)) {
        return;
    }
    if (auto shown = m_renderer->present_again(); !shown) {
        log::warning("repeat present failed: {}", shown.error().describe());
        return;
    }
    if (m_diagnostics != nullptr) {
        m_diagnostics->on_present_repeated();
    }
}

std::optional<VideoPipeline::ReadyPicture>
VideoPipeline::decode_batch(KeyframeGate& gate, const std::deque<protocol::AssembledFrame>& batch) {
    std::optional<ReadyPicture> latest;
    for (const auto& frame : batch) {
        const auto decision =
            gate.on_frame(frame.info.keyframe, frame.frames_skipped, Clock::now());
        if (decision.request_keyframe) {
            request_keyframe();
        }
        if (!decision.decode) {
            record([](StreamStatistics& stats) { stats.on_frames_discarded(1); });
            continue;
        }
        const std::uint64_t decode_started = monotonic_microseconds();
        auto picture = m_decoder->decode(frame.data, frame.info.frame_number);
        if (!picture) {
            log::warning("decode error: {}", picture.error().describe());
            gate.on_decode_error();
            latest.reset();
            record([](StreamStatistics& stats) { stats.on_frames_discarded(1); });
            continue;
        }
        const std::uint64_t decode_us = monotonic_microseconds() - decode_started;
        record([decode_us](StreamStatistics& stats) { stats.on_frame_decoded(decode_us); });
        if (latest) {
            record([](StreamStatistics& stats) { stats.on_frame_superseded(); });
        }
        // Every decode() call releases the previous picture, even one that outputs nothing.
        latest.reset();
        if (*picture && (*picture)->frame_number && m_diagnostics != nullptr) {
            // Frame numbers are u32 and wrap: the distance back from the frame just decoded.
            const auto decoded_number = static_cast<std::uint32_t>(*(*picture)->frame_number);
            const std::uint32_t behind = frame.info.frame_number - decoded_number;
            m_diagnostics->on_decoder_output(behind);
        }
        if (*picture) {
            latest = ReadyPicture{
                .picture = **picture,
                .capture_time_us = frame.info.capture_time_us,
            };
        }
    }
    return latest;
}

void VideoPipeline::show(const ReadyPicture& ready) {
    const std::uint64_t wait_started = monotonic_microseconds();
    if (!m_renderer->wait_until_ready(k_present_wait)) {
        // The display is stuck (e.g. the window is being dragged); try the next frame.
        record([](StreamStatistics& stats) { stats.on_frame_superseded(); });
        return;
    }
    const std::uint64_t waited_us = monotonic_microseconds() - wait_started;
    m_renderer->set_low_latency(m_low_latency.load(std::memory_order_relaxed));
    if (auto shown = m_renderer->present(ready.picture); !shown) {
        log::warning("present failed: {}", shown.error().describe());
        return;
    }
    m_presented.fetch_add(1, std::memory_order_relaxed);
    const std::uint64_t now_us = monotonic_microseconds();
    record([&ready, waited_us, now_us](StreamStatistics& stats) {
        stats.on_frame_presented(ready.capture_time_us, now_us, waited_us);
    });
    if (m_diagnostics != nullptr) {
        m_diagnostics->on_present(now_us);
        record_display_timing();
    }
}

void VideoPipeline::record_display_timing() {
    const DisplayTiming timing = m_renderer->poll_display_timing();
    if (!timing.available) {
        m_diagnostics->on_display_timing_unavailable();
    } else if (timing.present_to_screen_us) {
        m_diagnostics->on_displayed(*timing.present_to_screen_us);
    }
}

void VideoPipeline::request_keyframe() {
    record([](StreamStatistics& stats) { stats.on_keyframe_request(); });
    if (m_request_keyframe) {
        m_request_keyframe();
    }
}

} // namespace viewport::client

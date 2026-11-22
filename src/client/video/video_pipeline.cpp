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

#include "client/video/keyframe_gate.hpp"
#include "client/video/video_decoder.hpp"
#include "client/video/video_device.hpp"
#include "client/video/video_renderer.hpp"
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
constexpr unsigned k_size_shift = 32;
constexpr std::uint64_t k_size_mask = 0xFFFF'FFFFU;

} // namespace

VideoPipeline::VideoPipeline(
    std::unique_ptr<VideoDecoder> decoder,
    std::unique_ptr<VideoRenderer> renderer,
    KeyframeRequest request
)
    : m_decoder{std::move(decoder)},
      m_renderer{std::move(renderer)},
      m_request_keyframe{std::move(request)} {}

Result<std::unique_ptr<VideoPipeline>> VideoPipeline::start(
    const VideoDevice& device, HWND window, protocol::Codec codec, KeyframeRequest request_keyframe
) {
    auto decoder = VideoDecoder::create(codec, device);
    if (!decoder) {
        return std::unexpected{std::move(decoder.error())};
    }
    auto renderer = VideoRenderer::create(device, window);
    if (!renderer) {
        return std::unexpected{std::move(renderer.error())};
    }
    // Private constructor, so std::make_unique cannot be used.
    std::unique_ptr<VideoPipeline> pipeline{
        new VideoPipeline{std::move(*decoder), std::move(*renderer), std::move(request_keyframe)}
    };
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
    while (!stop.stop_requested()) {
        {
            std::unique_lock lock{m_mutex};
            m_wake.wait_for(lock, stop, k_idle_wait, [this] {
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
            batch.clear();
            gate.on_decode_error();
        }

        const auto latest = decode_batch(gate, batch);
        batch.clear();
        if (latest) {
            show(*latest);
        }
    }
}

std::optional<DecodedPicture>
VideoPipeline::decode_batch(KeyframeGate& gate, const std::deque<protocol::AssembledFrame>& batch) {
    std::optional<DecodedPicture> latest;
    for (const auto& frame : batch) {
        const auto decision =
            gate.on_frame(frame.info.keyframe, frame.frames_skipped, Clock::now());
        if (decision.request_keyframe && m_request_keyframe) {
            m_request_keyframe();
        }
        if (!decision.decode) {
            continue;
        }
        auto picture = m_decoder->decode(frame.data);
        if (!picture) {
            log::warning("decode error: {}", picture.error().describe());
            gate.on_decode_error();
            latest.reset();
            continue;
        }
        // Every decode() call releases the previous picture, even one that outputs nothing.
        latest = *picture;
    }
    return latest;
}

void VideoPipeline::show(const DecodedPicture& picture) {
    if (!m_renderer->wait_until_ready(k_present_wait)) {
        return; // the display is stuck (e.g. the window is being dragged); try the next frame
    }
    m_renderer->set_low_latency(m_low_latency.load(std::memory_order_relaxed));
    if (auto shown = m_renderer->present(picture); !shown) {
        log::warning("present failed: {}", shown.error().describe());
        return;
    }
    m_presented.fetch_add(1, std::memory_order_relaxed);
}

} // namespace viewport::client

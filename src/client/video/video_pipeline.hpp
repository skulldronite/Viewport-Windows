// Decodes and displays the stream on one dedicated thread. The decoder and the swap chain are
// created on the window's thread, then used only by the video thread.
//
// Encoded frames queue, because every predicted frame must be decoded; decoded pictures do not:
// after decoding everything that has arrived, only the newest picture is shown. If the decoder
// ever falls far behind, the backlog is discarded and a keyframe requested, instead of playing
// stale frames. A KeyframeGate keeps the decoder from starting or resuming mid-stream.
//
// A picture that no newer one follows within about one refresh is presented once more: some old
// drivers (Intel HD 4000) only show a presented frame once the next one is presented, which made
// typed text appear only with the next keystroke or caret blink.
//
// Decoding and presentation are recorded in an optional StreamStatistics, display timing in
// optional Diagnostics.

#pragma once

#include <windows.h>

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <stop_token>
#include <thread>

#include "client/video/diagnostics.hpp"
#include "client/video/keyframe_gate.hpp"
#include "client/video/stream_statistics.hpp"
#include "client/video/video_decoder.hpp"
#include "client/video/video_device.hpp"
#include "client/video/video_renderer.hpp"
#include "common/error.hpp"
#include "protocol/control_messages.hpp"
#include "protocol/video_framing.hpp"

namespace viewport::client {

class VideoPipeline {
public:
    /// Called on the video thread when the host must send a keyframe.
    using KeyframeRequest = std::function<void()>;

    /// Encoded frames that may wait for the decoder before the backlog is discarded.
    static constexpr std::size_t k_max_backlog = 12;

    /// Creates the decoder and the renderer for `window` on the calling thread, which must be the
    /// window's thread (DXGI may send it messages while creating the swap chain), then starts the
    /// video thread.
    [[nodiscard]] static Result<std::unique_ptr<VideoPipeline>> start(
        const VideoDevice& device,
        HWND window,
        protocol::Codec codec,
        KeyframeRequest request_keyframe,
        StreamStatistics* statistics = nullptr, ///< If set, must outlive the pipeline.
        Diagnostics* diagnostics = nullptr      ///< If set, must outlive the pipeline.
    );

    VideoPipeline(const VideoPipeline&) = delete;
    VideoPipeline& operator=(const VideoPipeline&) = delete;
    VideoPipeline(VideoPipeline&&) = delete;
    VideoPipeline& operator=(VideoPipeline&&) = delete;
    ~VideoPipeline();

    /// Queues a received frame for decoding. Safe from any thread.
    void submit(protocol::AssembledFrame frame);

    /// The window's client area changed size (physical pixels). Safe from any thread.
    void resize(UINT width, UINT height) noexcept;

    /// Present without waiting for the display refresh (may tear). Safe from any thread.
    void set_low_latency(bool enabled) noexcept {
        m_low_latency.store(enabled, std::memory_order_relaxed);
    }

    /// Whether the display allows presenting without waiting for a refresh (set at creation).
    [[nodiscard]] bool tearing_supported() const noexcept {
        return m_renderer->tearing_supported();
    }

    [[nodiscard]] std::uint64_t frames_presented() const noexcept {
        return m_presented.load(std::memory_order_relaxed);
    }

private:
    /// A decoded picture and when the host captured it.
    struct ReadyPicture {
        DecodedPicture picture;
        std::uint64_t capture_time_us = 0;
    };

    VideoPipeline(
        std::unique_ptr<VideoDecoder> decoder,
        std::unique_ptr<VideoRenderer> renderer,
        KeyframeRequest request,
        StreamStatistics* statistics,
        Diagnostics* diagnostics
    );

    void run(const std::stop_token& stop);
    /// Decodes every frame the gate allows; returns the newest picture, if any.
    [[nodiscard]] std::optional<ReadyPicture>
    decode_batch(KeyframeGate& gate, const std::deque<protocol::AssembledFrame>& batch);
    void show(const ReadyPicture& ready);
    void request_keyframe();
    /// Presents the latest picture a second time (see k_repeat_after in the source).
    void repeat_last();
    void record_display_timing();

    /// Runs `record_into` on the statistics, if there are any.
    template <typename Record>
    void record(const Record& record_into) const {
        if (m_statistics != nullptr) {
            record_into(*m_statistics);
        }
    }

    std::unique_ptr<VideoDecoder> m_decoder;   ///< Used only on the video thread once started.
    std::unique_ptr<VideoRenderer> m_renderer; ///< Used only on the video thread once started.
    KeyframeRequest m_request_keyframe;
    StreamStatistics* m_statistics;
    Diagnostics* m_diagnostics;

    std::mutex m_mutex; ///< Guards m_queue.
    std::condition_variable_any m_wake;
    std::deque<protocol::AssembledFrame> m_queue;

    std::atomic<std::uint64_t> m_pending_size{0}; ///< (width << 32 | height), 0 = none.
    std::atomic<bool> m_low_latency{false};
    std::atomic<std::uint64_t> m_presented{0};
    std::jthread m_thread; ///< Last member: joined before the others are destroyed.
};

} // namespace viewport::client

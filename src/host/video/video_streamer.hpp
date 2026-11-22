// Captures, converts and encodes the desktop on its own thread and hands each encoded frame to a
// sink (which packetises, encrypts and sends it).
//
// Latency rules: a new desktop image is encoded immediately once its slot on the stream's frame
// grid has come (FramePacer: a 144 Hz desktop is capped at the stream's rate without drifting
// below it); images arriving faster are replaced by newer ones, never queued; an unchanged
// desktop sends nothing; a keyframe request re-encodes the latest image even if nothing changed.
// Lost capture access (mode change, full-screen exclusive app, secure desktop) is recovered by
// rebuilding the capture, followed by a keyframe.
//
// Mouse pointer changes seen by the capture go to a separate sink, on the streamer thread.
// Every k_stats_interval the streamer logs what it sent (SendStatistics). While streaming, the
// process runs with Windows' 1 ms timer resolution so short waits end on time.

#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <stop_token>
#include <thread>

#include "common/error.hpp"
#include "host/video/input_activity.hpp"
#include "host/video/pointer_shape.hpp"
#include "protocol/control_messages.hpp"
#include "protocol/video_framing.hpp"

namespace viewport::host {

/// Receives each encoded frame on the streamer thread. Keep it fast: it sits on the latency path.
using FrameSink = std::function<void(const protocol::FrameInfo&, std::span<const std::byte>)>;
/// Receives pointer shape and visibility changes on the streamer thread. May be empty.
using PointerSink = std::function<void(const PointerUpdate&)>;

class VideoStreamer {
public:
    /// Starts streaming `stream` (codec, size, rate, bitrate). Returns once the GPU, capture and
    /// encoder are running, or with the reason they could not start.
    /// `input` (optional, must outlive the streamer) lets the statistics measure how long the
    /// desktop takes to change after an input.
    [[nodiscard]] static Result<std::unique_ptr<VideoStreamer>> start(
        const protocol::StreamStarted& stream,
        FrameSink sink,
        PointerSink pointer_sink = {},
        const InputActivity* input = nullptr
    );

    VideoStreamer(const VideoStreamer&) = delete;
    VideoStreamer& operator=(const VideoStreamer&) = delete;
    VideoStreamer(VideoStreamer&&) = delete;
    VideoStreamer& operator=(VideoStreamer&&) = delete;
    ~VideoStreamer();

    /// The next frame will be a keyframe (sent promptly even if the desktop is unchanged).
    void request_keyframe() noexcept {
        m_keyframe_requested.store(true, std::memory_order_release);
    }

    [[nodiscard]] std::uint64_t frames_sent() const noexcept {
        return m_frames_sent.load(std::memory_order_relaxed);
    }

private:
    class Pipeline;

    VideoStreamer(
        const protocol::StreamStarted& stream,
        FrameSink sink,
        PointerSink pointer_sink,
        const InputActivity* input
    );

    void run(const std::stop_token& stop, const std::function<void(Status)>& started);
    void stream_loop(Pipeline& pipeline, const std::stop_token& stop);

    protocol::StreamStarted m_stream;
    FrameSink m_sink;
    PointerSink m_pointer_sink;
    const InputActivity* m_input;
    std::atomic<bool> m_keyframe_requested{true};
    std::atomic<std::uint64_t> m_frames_sent{0};
    std::jthread m_thread; ///< Last member: joined before the others are destroyed.
};

} // namespace viewport::host

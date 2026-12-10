// Captures, converts and encodes the desktop on its own thread and hands each encoded frame to a
// sink (which packetises, encrypts and sends it). At start it chooses the encoding chip and a
// codec both it and the client support (encoder_choice.hpp), then the stream's size and bitrate
// (stream_config.hpp).
//
// Latency rules: a new desktop image is encoded immediately once its slot on the stream's frame
// grid has come (FramePacer: a 144 Hz desktop is capped at the stream's rate without drifting
// below it); images arriving faster are replaced by newer ones, never queued; an unchanged
// desktop sends nothing; a keyframe request re-encodes the latest image even if nothing changed.
// Lost capture access (mode change, full-screen exclusive app, secure desktop) is recovered by
// rebuilding the capture (on whichever chip now drives the monitor), followed by a keyframe.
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
#include "host/broker/stream_config.hpp"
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
    /// Starts streaming what `request` asks for, from a desktop of `source` size. Returns once
    /// the GPU, capture and encoder are running (stream() then tells what was chosen), or with
    /// the reason they could not start.
    [[nodiscard]] static Result<std::unique_ptr<VideoStreamer>> start(
        const protocol::StreamRequest& request,
        SourceSize source,
        FrameSink sink,
        PointerSink pointer_sink = {}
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

    /// The stream as configured: codec, size, rate and bitrate.
    [[nodiscard]] const protocol::StreamStarted& stream() const noexcept { return m_stream; }

    [[nodiscard]] std::uint64_t frames_sent() const noexcept {
        return m_frames_sent.load(std::memory_order_relaxed);
    }

private:
    class Pipeline;

    VideoStreamer(
        const protocol::StreamRequest& request,
        SourceSize source,
        FrameSink sink,
        PointerSink pointer_sink
    );

    void run(const std::stop_token& stop, const std::function<void(Status)>& started);
    void stream_loop(Pipeline& pipeline, const std::stop_token& stop);

    protocol::StreamRequest m_request;
    SourceSize m_source;
    protocol::StreamStarted m_stream; ///< Written by the thread before start() returns.
    FrameSink m_sink;
    PointerSink m_pointer_sink;
    std::atomic<bool> m_keyframe_requested{true};
    std::atomic<std::uint64_t> m_frames_sent{0};
    std::jthread m_thread; ///< Last member: joined before the others are destroyed.
};

} // namespace viewport::host

// Plays one session's stream: the stream window, the decode/display pipeline, the UDP receiver
// that feeds it and the statistics reporter. Create and destroy it on the UI thread.
//
// Members are destroyed in reverse order: the reporter stops, the receiver stops feeding the
// pipeline, then the pipeline stops using the window, then the window goes, and the statistics
// they all recorded into go last. The swap chain is windowed (never
// exclusive full screen), so DXGI does not send the window messages from the video thread and
// joining that thread on the UI thread cannot deadlock.

#pragma once

#include <cstdint>
#include <functional>
#include <memory>

#include "client/stats_reporter.hpp"
#include "client/ui/stream_window.hpp"
#include "client/video/diagnostics.hpp"
#include "client/video/media_receiver.hpp"
#include "client/video/stream_statistics.hpp"
#include "client/video/video_device.hpp"
#include "client/video/video_pipeline.hpp"
#include "common/error.hpp"
#include "protocol/control_messages.hpp"
#include "session/client_session.hpp"

namespace viewport::client {

class StreamPlayer {
public:
    /// `session` must outlive the player: keyframe requests and statistics go through it.
    /// `close_requested` runs on the UI thread when the user closes the stream window; it must not
    /// destroy the player synchronously (post a message instead).
    [[nodiscard]] static Result<std::unique_ptr<StreamPlayer>> start(
        const VideoDevice& device,
        const session::ClientSession& session,
        session::ClientSession::DatagramKeys keys,
        const protocol::StreamStarted& stream,
        std::function<void()> close_requested
    );

    StreamPlayer(const StreamPlayer&) = delete;
    StreamPlayer& operator=(const StreamPlayer&) = delete;
    StreamPlayer(StreamPlayer&&) = delete;
    StreamPlayer& operator=(StreamPlayer&&) = delete;
    ~StreamPlayer();

    void set_cursor(const protocol::CursorShape& shape) { m_window->set_cursor(shape); }
    void set_cursor_visible(bool visible) { m_window->set_cursor_visible(visible); }

    [[nodiscard]] std::uint64_t frames_presented() const noexcept {
        return m_pipeline->frames_presented();
    }

private:
    StreamPlayer() = default;

    std::unique_ptr<StreamStatistics> m_statistics;
    std::unique_ptr<Diagnostics> m_diagnostics;
    std::unique_ptr<StreamWindow> m_window;
    std::unique_ptr<VideoPipeline> m_pipeline;
    std::unique_ptr<MediaReceiver> m_receiver;
    std::unique_ptr<StatsReporter> m_reporter;
};

} // namespace viewport::client

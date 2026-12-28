// Shows one stream. The stream window and the decode/display pipeline live as long as the stream
// is on screen; the network side (the UDP receiver and the statistics reporter) belongs to the
// session that currently feeds it. When a connection drops, detach() stops the network side and
// the last picture stays on screen under a "reconnecting" banner; attach() connects the resumed
// session. Create, use and destroy it on the UI thread.
//
// When the stream includes the PC's sound, an AudioPlayer plays it; like the picture it stays
// across reconnections.
//
// Members are destroyed in reverse order: the reporter stops, the receiver stops feeding the
// pipeline and the sound, the sound stops, then the pipeline stops using the window, then the
// window goes, and the statistics they all recorded into go last. The swap chain is windowed (never
// exclusive full screen), so DXGI does not send the window messages from the video thread and
// joining that thread on the UI thread cannot deadlock.

#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string_view>

#include "client/audio/audio_player.hpp"
#include "client/stats_reporter.hpp"
#include "client/ui/stream_window.hpp"
#include "client/video/media_receiver.hpp"
#include "client/video/stream_statistics.hpp"
#include "client/video/video_device.hpp"
#include "client/video/video_pipeline.hpp"
#include "common/error.hpp"
#include "net/endpoint.hpp"
#include "protocol/control_messages.hpp"
#include "session/client_session.hpp"

namespace viewport::client {

class StreamPlayer {
public:
    /// Opens the stream window for `stream` from `host` (not yet fed by any session; see
    /// attach). `device` must outlive the player. `close_requested` runs on the UI thread when
    /// the user closes the window; it must not destroy the player synchronously. `dropped` is
    /// told about files dropped on the picture.
    [[nodiscard]] static Result<std::unique_ptr<StreamPlayer>> start(
        const VideoDevice& device,
        const net::Endpoint& host,
        const protocol::StreamStarted& stream,
        std::function<void()> close_requested,
        decltype(StreamWindow::Events::dropped) dropped
    );

    StreamPlayer(const StreamPlayer&) = delete;
    StreamPlayer& operator=(const StreamPlayer&) = delete;
    StreamPlayer(StreamPlayer&&) = delete;
    StreamPlayer& operator=(StreamPlayer&&) = delete;
    ~StreamPlayer();

    /// Lets `session` feed the window with `stream`: its video, keyframe requests and
    /// statistics. `session` must stay alive until detach() (or the player's end).
    [[nodiscard]] Status attach(
        const session::ClientSession& session,
        session::ClientSession::DatagramKeys keys,
        const protocol::StreamStarted& stream
    );

    /// The session is gone: stop receiving and forget what was held for the host. The last
    /// picture stays on screen.
    void detach();

    /// Fills the screen, as Ctrl+Alt+Enter does.
    void enter_full_screen();

    /// Shows or hides the "reconnecting" banner over the picture.
    void show_reconnecting(std::chrono::steady_clock::time_point deadline);
    void hide_reconnecting();

    void set_cursor(const protocol::CursorShape& shape) { m_window->set_cursor(shape); }
    void set_cursor_visible(bool visible) { m_window->set_cursor_visible(visible); }

    /// false: the picture is never shown bigger than it is (sharper for a smaller screen).
    void set_enlarge(bool enabled);

private:
    explicit StreamPlayer(const VideoDevice& device) noexcept : m_device{&device} {}

    /// (Re)creates the pipeline for `stream` (on the window's thread, as it requires).
    [[nodiscard]] Status start_pipeline(const protocol::StreamStarted& stream);
    /// Starts or stops the sound to match `stream`.
    void configure_audio(const protocol::StreamStarted& stream);
    /// On the video thread: asks the attached session's host for a keyframe.
    void request_keyframe();

    const VideoDevice* m_device;
    protocol::StreamStarted m_stream;
    bool m_enlarge = true; ///< Also given to each new pipeline.

    /// Sends what a button over the picture asks of the host; "what" names it in the log.
    void send(const protocol::ControlMessage& request, std::string_view what);

    std::mutex m_session_mutex; ///< Guards m_session, read on the video thread.
    const session::ClientSession* m_session = nullptr;

    std::unique_ptr<StreamStatistics> m_statistics;
    std::unique_ptr<StreamWindow> m_window;
    std::unique_ptr<VideoPipeline> m_pipeline;
    std::unique_ptr<AudioPlayer> m_audio; ///< Only while the stream includes sound.
    std::unique_ptr<MediaReceiver> m_receiver;
    std::unique_ptr<StatsReporter> m_reporter;
};

} // namespace viewport::client

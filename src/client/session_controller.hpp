// The client's session logic, apart from the connect window's controls: connecting with the PIN,
// showing the stream, and getting it back after a lost connection.
//
// Connecting and reconnecting block for seconds, so they run on a worker thread. Their results,
// and news from the session thread (through the mailbox), reach the UI thread through `wake`
// (which posts a window message; the window then calls on_wake()). Everything else runs on the
// UI thread. A worker that is no longer wanted (the user gave up) is not waited for: it is set
// aside, its result is ignored, and it is joined when the controller goes.

#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <stop_token>
#include <string>
#include <thread>
#include <vector>

#include "client/saved_pcs.hpp"
#include "client/session_connect.hpp"
#include "client/session_mailbox.hpp"
#include "client/stream_player.hpp"
#include "client/stream_quality.hpp"
#include "client/video/video_device.hpp"
#include "clipboard/clipboard_share.hpp"
#include "clipboard/clipboard_sync.hpp"
#include "common/error.hpp"
#include "common/keep_awake.hpp"
#include "crypto/pin.hpp"
#include "net/endpoint.hpp"
#include "protocol/control_messages.hpp"
#include "session/client_session.hpp"

namespace viewport::client {

class SessionController {
public:
    enum class Stage : std::uint8_t {
        Idle,
        Connecting,
        Connected,
        Reconnecting,
    };

    /// How the controller shows itself; all called on the UI thread.
    struct View {
        std::function<void(Stage)> stage_changed;
        std::function<void(const std::string&)> show_status;
        /// A connection succeeded: the PC to remember.
        std::function<void(const SavedPc&)> pc_connected;
        /// The connect window hides while the stream window is up.
        std::function<void(bool visible)> show_connect_window;
    };

    /// `wake` is called on any thread; it must make the UI thread call on_wake() soon.
    SessionController(View view, std::function<void()> wake);

    SessionController(const SessionController&) = delete;
    SessionController& operator=(const SessionController&) = delete;
    SessionController(SessionController&&) = delete;
    SessionController& operator=(SessionController&&) = delete;
    ~SessionController();

    /// Starts connecting with the PIN (only when idle).
    void connect(const net::Endpoint& host, const crypto::Pin& pin);

    /// The user ends the session, or stops reconnecting.
    void disconnect();

    /// Applies what the worker and the session reported. UI thread only.
    void on_wake();

    /// Whether to keep this laptop awake while a stream is up.
    void set_keep_awake(bool enabled);

    /// Whether to ask for the PC's sound (from the next connection on).
    void set_audio(bool enabled) noexcept { m_extras.audio = enabled; }

    /// Whether to share the clipboard with the PC (from the next connection on).
    void set_clipboard(protocol::ClipboardMode mode) noexcept { m_extras.clipboard = mode; }

    /// Whether copied files cross before they are pasted (from the next connection on).
    void set_send_copies_at_once(bool at_once) noexcept { m_extras.send_copies_at_once = at_once; }

    /// The PC's drop tile under its own taskbar icon (from the next connection on).
    void set_separate_tile_icon(bool separate) noexcept { m_extras.separate_tile_icon = separate; }

    /// The picture size and bitrate to ask for (from the next connection on).
    void set_quality(const StreamQuality& quality) noexcept { m_quality = quality; }

    /// Whether the picture may be shown bigger than the PC's screen (applies at once).
    void set_enlarge(bool enabled);

    [[nodiscard]] Stage stage() const noexcept { return m_stage; }

private:
    /// What a worker hands back: the session (or why there is none), and for a first
    /// connection the GPU it will be decoded on.
    struct Outcome {
        std::uint64_t generation = 0;
        Result<std::unique_ptr<session::ClientSession>> session;
        std::optional<VideoDevice> device;
    };

    void start_worker(std::move_only_function<Outcome(const std::stop_token&)> work);
    void retire_worker();
    void on_outcome(Outcome outcome);
    void on_mail(SessionMailbox::Mail mail);
    void start_stream(const protocol::StreamStarted& stream);
    void attach_stream(const protocol::StreamStarted& stream);
    void begin_reconnect();
    void end_session(const std::string& status);
    void set_stage(Stage next);
    /// The callbacks a session of generation reports through.
    [[nodiscard]] session::ClientSessionEvents session_events(std::uint64_t generation);
    /// Stops whichever way the clipboard is shared, and drag and drop.
    void stop_clipboard() noexcept;
    /// The bulk connection, once the PC has answered the stream request: drag and drop, and
    /// the "Everything" clipboard if that is wanted.
    void share_bulk();
    /// Shares the clipboard through the current session, if the user wants that.
    void share_clipboard();
    void update_keep_awake();
    /// A new generation: news from every earlier session is ignored from now on.
    [[nodiscard]] std::uint64_t next_generation();

    View m_view;
    std::function<void()> m_wake;
    Stage m_stage = Stage::Idle;
    bool m_keep_awake_enabled = true;
    SessionExtras m_extras;
    StreamQuality m_quality;
    bool m_enlarge_enabled = true;
    bool m_stream_closed = false; ///< The user closed the stream window (UI thread only).
    std::uint64_t m_generation = 0;

    SessionMailbox m_mailbox; ///< Before the sessions, which report into it.
    /// Also before them, and stopped before m_session goes: it sends through that.
    clipboard::ClipboardSync m_clipboard;
    clipboard::ClipboardShare m_share;
    VideoDevice m_device;
    std::unique_ptr<session::ClientSession> m_session;
    std::unique_ptr<StreamPlayer> m_player; ///< After m_session: it must be destroyed first.
    std::optional<KeepAwake> m_awake;
    /// The host's cursor as last reported, applied to each new stream window.
    std::optional<protocol::CursorShape> m_cursor;
    bool m_cursor_visible = true;

    std::mutex m_outcome_mutex; ///< Guards m_outcome, written by the worker.
    std::optional<Outcome> m_outcome;

    // Last: joined before the members their sessions report into are destroyed.
    std::jthread m_worker;
    std::vector<std::jthread> m_retired;
};

} // namespace viewport::client

// The host's network service. Two threads:
//
// - The acceptor takes new connections and runs their handshakes, so a slow or hostile
//   connection never stalls the running session. A PIN connection is refused as busy while a
//   session runs, but welcome while a lost session waits (it replaces that one). A resume
//   connection is accepted while the session it resumes still runs (the client noticed the drop
//   first and takes it over) or while it waits (see ResumeSlot).
// - The session thread runs one session's control loop at a time.
//
// Also: a fresh PIN after every PIN connection; after `max_failed_attempts` wrong PINs, a new PIN
// and a cooldown for PIN connections that doubles each time (capped), so guessing stays
// impractical (resume keys cannot be guessed, so the cooldown does not apply to them). A client
// that stops responding is "lost": its session waits `resume_grace` for it to come back. Sessions
// ended on purpose (either side's Disconnect, the host closing) never wait. The client's periodic
// stream statistics go to the host's log.

#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <stop_token>
#include <string>
#include <thread>

#include "common/error.hpp"
#include "crypto/credential.hpp"
#include "crypto/pin.hpp"
#include "net/endpoint.hpp"
#include "net/tcp.hpp"
#include "protocol/constants.hpp"
#include "protocol/control_messages.hpp"
#include "session/control_channel.hpp"
#include "session/handshake_io.hpp"
#include "session/resume_slot.hpp"

namespace viewport::session {

struct HostServerOptions {
    net::BindScope scope = net::BindScope::AnyInterface;
    std::uint16_t port = protocol::k_default_port;
    int max_failed_attempts = 5;
    std::chrono::milliseconds first_lockout{std::chrono::seconds{10}};
    std::chrono::milliseconds max_lockout{std::chrono::minutes{5}};
    /// A client that sends nothing (not even a ping) for this long is lost.
    std::chrono::milliseconds idle_timeout{std::chrono::seconds{3}};
    /// How long a lost session waits for its client to come back.
    std::chrono::milliseconds resume_grace{k_default_resume_grace};
};

/// The authenticated session's datagram keys, handed to the media layer.
struct SessionDatagramKeys {
    crypto::Key send;    ///< Seals host -> client datagrams.
    crypto::Key receive; ///< Opens client -> host datagrams.
};

/// Called on the server's threads (pin_changed also on the thread calling new_pin()): keep them
/// short, e.g. post a window message. Never destroy the HostServer from inside one.
struct HostServerEvents {
    std::function<void(const crypto::Pin&)> pin_changed;
    /// A session started (also one that resumed after a lost connection).
    std::function<void(const net::Endpoint&, SessionDatagramKeys)> client_connected;
    /// The session ended for good: on purpose, or lost and not resumed in time.
    std::function<void(const std::string& reason)> client_disconnected;
    /// The connection was lost; the session now waits `resume_grace` for the client.
    std::function<void(const net::Endpoint&)> client_lost;
    std::function<void(const net::Endpoint&)> wrong_pin;
    /// Required: turns a client's request into the stream the host will send (and starts it).
    std::function<protocol::StreamStarted(const protocol::StreamRequest&)> configure_stream;
    /// The client's decoder lost sync and needs a keyframe.
    std::function<void()> keyframe_requested;
    /// The client pressed its Ctrl+Alt+Del button.
    std::function<void()> secure_attention;
    /// A piece of what was copied on the client's computer.
    std::function<void(const protocol::ClipboardChunk&)> clipboard_received;
    /// The client pressed its Lock button.
    std::function<void()> lock_requested;
    /// The client opened the running session's bulk connection.
    std::function<void(std::unique_ptr<ControlChannel>)> bulk_connected;
};

class HostServer {
public:
    /// Binds the port, generates the first PIN and starts the server threads.
    [[nodiscard]] static Result<std::unique_ptr<HostServer>>
    start(const HostServerOptions& options, HostServerEvents events);

    HostServer(const HostServer&) = delete;
    HostServer& operator=(const HostServer&) = delete;
    HostServer(HostServer&&) = delete;
    HostServer& operator=(HostServer&&) = delete;

    /// Tells a connected client the host is closing, then stops the threads.
    ~HostServer();

    [[nodiscard]] crypto::Pin pin() const;

    /// Replaces the PIN (the "New PIN" button). Does not affect a connected client.
    void new_pin();

    /// Ends the current session, or stops waiting for a lost one (the "Disconnect" button).
    void disconnect_client() noexcept;

    /// Sends a message to the connected client (e.g. a cursor change). Safe from any thread;
    /// fails with ErrorKind::Closed when no client is connected.
    [[nodiscard]] Status send_to_client(const protocol::ControlMessage& message);

    [[nodiscard]] std::uint16_t port() const noexcept { return m_listener.port(); }

private:
    using Clock = std::chrono::steady_clock;

    enum class Ending : std::uint8_t {
        Deliberate, ///< Either side ended it on purpose: no waiting.
        Lost,       ///< The connection broke or went silent: wait for the client.
        Replaced,   ///< A resumed connection took over.
    };
    struct SessionEnd {
        Ending ending = Ending::Deliberate;
        std::string reason;
    };

    HostServer(
        const HostServerOptions& options,
        HostServerEvents events,
        net::TcpListener listener,
        crypto::Pin pin
    );

    // Acceptor thread (host_connections.cpp).
    void accept_loop(const std::stop_token& stop);
    void handle_connection(net::TcpConnection connection);
    [[nodiscard]] CredentialChoice choose_credential(crypto::CredentialKind kind);
    void hand_over(EstablishedSession session);
    void record_wrong_attempt(const net::Endpoint& peer);
    void rotate_pin();

    // Session thread (host_server.cpp).
    void session_loop(const std::stop_token& stop);
    /// The next session to run, if one arrives within a poll slice; also expires a waiting one.
    [[nodiscard]] std::optional<EstablishedSession> wait_for_session(const std::stop_token& stop);
    [[nodiscard]] SessionEnd run_session(EstablishedSession& session, const std::stop_token& stop);
    /// What a message means for the session: std::nullopt to continue.
    [[nodiscard]] std::optional<SessionEnd>
    handle_message(ControlChannel& control, const protocol::ControlMessage& message);
    void finish_session(const net::Endpoint& peer, const SessionEnd& end);
    [[nodiscard]] bool takeover_pending();

    HostServerOptions m_options;
    HostServerEvents m_events;
    net::TcpListener m_listener;

    mutable std::mutex m_mutex; ///< Guards the members up to m_handoff_ready.
    crypto::Pin m_pin;
    int m_failed_attempts = 0;
    int m_lockouts = 0;
    Clock::time_point m_locked_until;
    ResumeSlot m_resume;
    std::optional<crypto::Key> m_bulk_key;       ///< Of the running session.
    std::optional<EstablishedSession> m_handoff; ///< From the acceptor, for the session thread.
    bool m_session_running = false;
    std::condition_variable_any m_handoff_ready;

    std::atomic<bool> m_disconnect_requested{false};

    std::mutex m_session_mutex;                 ///< Guards m_active_control.
    ControlChannel* m_active_control = nullptr; ///< The current session's channel, if any.

    // Last: joined (session thread first) before the other members are destroyed.
    std::jthread m_acceptor;
    std::jthread m_session_thread;
};

} // namespace viewport::session

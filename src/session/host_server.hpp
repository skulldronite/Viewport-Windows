// The host's network service. Runs on its own thread:
//
// - accepts one client at a time; other connections are told the host is busy, without
//   stalling the active session;
// - shows a fresh PIN after every successful connection;
// - after `max_failed_attempts` wrong PINs, shows a new PIN and refuses connections for a
//   cooldown that doubles each time (capped), so guessing stays impractical;
// - runs the session's control loop and drops clients that stop responding;
// - writes the client's periodic stream statistics to the host's log.

#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <stop_token>
#include <string>
#include <thread>

#include "common/error.hpp"
#include "crypto/pin.hpp"
#include "net/endpoint.hpp"
#include "net/tcp.hpp"
#include "protocol/constants.hpp"
#include "protocol/control_messages.hpp"
#include "session/control_channel.hpp"
#include "session/handshake_io.hpp"

namespace viewport::session {

struct HostServerOptions {
    net::BindScope scope = net::BindScope::AnyInterface;
    std::uint16_t port = protocol::k_default_port;
    int max_failed_attempts = 5;
    std::chrono::milliseconds first_lockout{std::chrono::seconds{10}};
    std::chrono::milliseconds max_lockout{std::chrono::minutes{5}};
    /// A client that sends nothing (not even a ping) for this long is dropped.
    std::chrono::milliseconds idle_timeout{std::chrono::seconds{5}};
};

/// Called on the server thread (pin_changed also on the thread calling new_pin()): keep them
/// short, e.g. post a window message. Never destroy the HostServer from inside one.
/// The authenticated session's datagram keys, handed to the media layer.
struct SessionDatagramKeys {
    crypto::Key send;    ///< Seals host -> client datagrams.
    crypto::Key receive; ///< Opens client -> host datagrams.
};

struct HostServerEvents {
    std::function<void(const crypto::Pin&)> pin_changed;
    std::function<void(const net::Endpoint&, SessionDatagramKeys)> client_connected;
    std::function<void(const std::string& reason)> client_disconnected;
    std::function<void(const net::Endpoint&)> wrong_pin;
    /// Required: turns a client's request into the stream the host will send (and starts it).
    std::function<protocol::StreamStarted(const protocol::StreamRequest&)> configure_stream;
    /// The client's decoder lost sync and needs a keyframe.
    std::function<void()> keyframe_requested;
};

class HostServer {
public:
    /// Binds the port, generates the first PIN and starts the server thread.
    [[nodiscard]] static Result<std::unique_ptr<HostServer>>
    start(const HostServerOptions& options, HostServerEvents events);

    HostServer(const HostServer&) = delete;
    HostServer& operator=(const HostServer&) = delete;
    HostServer(HostServer&&) = delete;
    HostServer& operator=(HostServer&&) = delete;

    /// Tells a connected client the host is closing, then stops the thread.
    ~HostServer();

    [[nodiscard]] crypto::Pin pin() const;

    /// Replaces the PIN (the "New PIN" button). Does not affect a connected client.
    void new_pin();

    /// Ends the current session, if any (the "Disconnect" button).
    void disconnect_client() noexcept;

    /// Sends a message to the connected client (e.g. a cursor change). Safe from any thread;
    /// fails with ErrorKind::Closed when no client is connected.
    [[nodiscard]] Status send_to_client(const protocol::ControlMessage& message);

    [[nodiscard]] std::uint16_t port() const noexcept { return m_listener.port(); }

private:
    class RejectQueue;

    HostServer(
        const HostServerOptions& options,
        HostServerEvents events,
        net::TcpListener listener,
        crypto::Pin pin
    );

    void run(const std::stop_token& stop);
    void handle_connection(
        net::TcpConnection connection, const std::stop_token& stop, RejectQueue& rejects
    );
    void run_session(EstablishedSession session, const std::stop_token& stop, RejectQueue& rejects);
    /// Returns why the session must end, or an empty string to continue.
    [[nodiscard]] std::string
    handle_message(ControlChannel& control, const protocol::ControlMessage& message);
    void refuse_waiting_clients(RejectQueue& rejects);
    void record_wrong_pin(const net::Endpoint& peer);
    [[nodiscard]] bool locked_out() const;
    void rotate_pin();

    HostServerOptions m_options;
    HostServerEvents m_events;
    net::TcpListener m_listener;

    mutable std::mutex m_pin_mutex;
    crypto::Pin m_pin;

    int m_failed_attempts = 0;
    int m_lockouts = 0;
    std::chrono::steady_clock::time_point m_locked_until;
    std::atomic<bool> m_disconnect_requested{false};

    std::mutex m_session_mutex;                 ///< Guards m_active_control.
    ControlChannel* m_active_control = nullptr; ///< The current session's channel, if any.

    std::jthread m_thread; ///< Last member: joined before the others are destroyed.
};

} // namespace viewport::session

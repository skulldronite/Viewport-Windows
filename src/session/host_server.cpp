#include "session/host_server.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <format>
#include <memory>
#include <mutex>
#include <stop_token>
#include <string>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

#include "common/clock.hpp"
#include "common/error.hpp"
#include "common/log.hpp"
#include "crypto/handshake.hpp"
#include "crypto/pin.hpp"
#include "net/endpoint.hpp"
#include "net/tcp.hpp"
#include "protocol/control_messages.hpp"
#include "protocol/stream_stats.hpp"
#include "session/control_channel.hpp"
#include "session/handshake_io.hpp"

namespace viewport::session {

namespace {

using Clock = std::chrono::steady_clock;

/// How long a rejected connection stays open so the rejection is delivered before the close.
constexpr std::chrono::seconds k_reject_linger{1};
/// Beyond this many lingering rejections, further connections are closed immediately.
constexpr std::size_t k_max_lingering_rejections = 8;

template <typename Callback, typename... Args>
void notify(const Callback& callback, Args&&... args) {
    if (callback) {
        callback(std::forward<Args>(args)...);
    }
}

void send_or_log(ControlChannel& control, const protocol::ControlMessage& message) {
    if (auto sent = control.send(message); !sent) {
        log::debug("could not send control message: {}", sent.error().describe());
    }
}

} // namespace

/// Connections that were told the host is busy or locked. Each stays open briefly: closing a
/// socket with unread data makes TCP send a reset, which can destroy the rejection in transit.
class HostServer::RejectQueue {
public:
    void add(net::TcpConnection connection, crypto::RejectReason reason) {
        if (m_pending.size() >= k_max_lingering_rejections) {
            connection.shutdown();
            return;
        }
        if (connection.send_frame(crypto::encode_reject(reason))) {
            m_pending.push_back(
                Pending{
                    .connection = std::move(connection),
                    .close_at = Clock::now() + k_reject_linger,
                }
            );
        }
    }

    /// Closes connections whose linger time is over.
    void service() {
        const auto now = Clock::now();
        std::erase_if(m_pending, [now](const Pending& pending) { return now >= pending.close_at; });
    }

private:
    struct Pending {
        net::TcpConnection connection;
        Clock::time_point close_at;
    };

    std::vector<Pending> m_pending;
};

HostServer::HostServer(
    const HostServerOptions& options,
    HostServerEvents events,
    net::TcpListener listener,
    crypto::Pin pin
)
    : m_options{options},
      m_events{std::move(events)},
      m_listener{std::move(listener)},
      m_pin{std::move(pin)} {}

Result<std::unique_ptr<HostServer>>
HostServer::start(const HostServerOptions& options, HostServerEvents events) {
    if (!events.configure_stream) {
        return make_unexpected(ErrorKind::InvalidArgument, "configure_stream is required");
    }
    auto listener = net::TcpListener::listen(options.scope, options.port);
    if (!listener) {
        return std::unexpected{Error{
            listener.error().kind(),
            std::format(
                "Port {} is unavailable (is another Viewport host running?). {}",
                options.port,
                listener.error().describe()
            ),
        }};
    }
    auto pin = crypto::Pin::generate();
    if (!pin) {
        return std::unexpected{std::move(pin.error())};
    }

    // Private constructor, so std::make_unique cannot be used.
    std::unique_ptr<HostServer> server{
        new HostServer{options, std::move(events), std::move(*listener), std::move(*pin)}
    };
    server->m_thread =
        std::jthread{[raw = server.get()](const std::stop_token& stop) { raw->run(stop); }};
    log::info("host listening on port {}", server->port());
    return server;
}

HostServer::~HostServer() {
    m_thread.request_stop();
    if (m_thread.joinable()) {
        m_thread.join();
    }
}

crypto::Pin HostServer::pin() const {
    const std::scoped_lock lock{m_pin_mutex};
    return m_pin;
}

void HostServer::new_pin() {
    rotate_pin();
}

Status HostServer::send_to_client(const protocol::ControlMessage& message) {
    const std::scoped_lock lock{m_session_mutex};
    if (m_active_control == nullptr) {
        return make_unexpected(ErrorKind::Closed, "no client is connected");
    }
    return m_active_control->send(message);
}

void HostServer::disconnect_client() noexcept {
    m_disconnect_requested.store(true, std::memory_order_release);
}

void HostServer::run(const std::stop_token& stop) {
    RejectQueue rejects;
    while (!stop.stop_requested()) {
        rejects.service();
        auto accepted = m_listener.accept(net::k_poll_slice);
        if (!accepted) {
            log::error("accept failed: {}", accepted.error().describe());
            std::this_thread::sleep_for(net::k_poll_slice);
            continue;
        }
        if (accepted->has_value()) {
            handle_connection(std::move(**accepted), stop, rejects);
        }
    }
}

void HostServer::handle_connection(
    net::TcpConnection connection, const std::stop_token& stop, RejectQueue& rejects
) {
    const net::Endpoint peer = connection.peer();
    if (locked_out()) {
        log::info("refusing {}: locked out after wrong PINs", net::to_string(peer));
        rejects.add(std::move(connection), crypto::RejectReason::LockedOut);
        return;
    }

    auto established = accept_client(std::move(connection), pin());
    if (!established) {
        if (established.error().kind() == ErrorKind::Authentication) {
            record_wrong_pin(peer);
        } else {
            log::info(
                "handshake with {} failed: {}", net::to_string(peer), established.error().describe()
            );
        }
        return;
    }

    m_failed_attempts = 0;
    m_lockouts = 0;
    rotate_pin(); // the PIN that was just used can never be used again
    m_disconnect_requested.store(false, std::memory_order_release);
    run_session(std::move(*established), stop, rejects);
}

void HostServer::run_session(
    EstablishedSession session, const std::stop_token& stop, RejectQueue& rejects
) {
    ControlChannel& control = *session.control;
    const net::Endpoint peer = control.peer();
    {
        const std::scoped_lock lock{m_session_mutex};
        m_active_control = &control;
    }
    log::info("client {} connected", net::to_string(peer));
    if (m_events.client_connected) {
        m_events.client_connected(
            peer,
            SessionDatagramKeys{
                .send = std::move(session.send_datagram_key),
                .receive = std::move(session.receive_datagram_key),
            }
        );
    }

    auto last_heard = Clock::now();
    std::string reason;
    while (reason.empty()) {
        if (stop.stop_requested()) {
            send_or_log(
                control,
                protocol::Disconnect{.reason = protocol::DisconnectReason::HostShuttingDown}
            );
            reason = "The host was closed.";
            break;
        }
        if (m_disconnect_requested.exchange(false, std::memory_order_acq_rel)) {
            send_or_log(
                control, protocol::Disconnect{.reason = protocol::DisconnectReason::UserRequested}
            );
            reason = "The client was disconnected.";
            break;
        }
        refuse_waiting_clients(rejects);
        rejects.service();

        auto message = control.receive(net::k_poll_slice);
        if (!message) {
            reason = message.error().describe();
        } else if (message->has_value()) {
            last_heard = Clock::now();
            reason = handle_message(control, **message);
        } else if (Clock::now() - last_heard > m_options.idle_timeout) {
            reason = "The client stopped responding.";
        }
    }

    {
        const std::scoped_lock lock{m_session_mutex};
        m_active_control = nullptr; // waits for a send in progress on another thread
    }
    control.close();
    log::info("client {} disconnected: {}", net::to_string(peer), reason);
    notify(m_events.client_disconnected, reason);
}

std::string
HostServer::handle_message(ControlChannel& control, const protocol::ControlMessage& message) {
    if (const auto* ping = std::get_if<protocol::Ping>(&message)) {
        const protocol::Pong pong{
            .sequence = ping->sequence,
            .ping_sent_at_us = ping->sent_at_us,
            .replied_at_us = monotonic_microseconds(),
        };
        if (auto sent = control.send(pong); !sent) {
            return sent.error().describe();
        }
        return {};
    }
    if (const auto* request = std::get_if<protocol::StreamRequest>(&message)) {
        if (auto sent = control.send(m_events.configure_stream(*request)); !sent) {
            return sent.error().describe();
        }
        return {};
    }
    if (std::holds_alternative<protocol::Disconnect>(message)) {
        return "The client disconnected.";
    }
    if (std::holds_alternative<protocol::KeyframeRequest>(message)) {
        notify(m_events.keyframe_requested);
        return {};
    }
    if (const auto* stats = std::get_if<protocol::ClientStats>(&message)) {
        // The client's view of the stream, next to the host's own "stream stats" lines.
        log::info("client stats: {}", protocol::describe(*stats));
        return {};
    }
    if (const auto* line = std::get_if<protocol::ClientLog>(&message)) {
        log::info("client {}", line->text); // printable ASCII only, checked when decoded
        return {};
    }
    // Ctrl+Alt+Del (SecureAttention) is wired up with the privilege model.
    log::debug("ignoring control message type {}", message.index());
    return {};
}

void HostServer::refuse_waiting_clients(RejectQueue& rejects) {
    for (;;) {
        auto waiting = m_listener.accept(std::chrono::milliseconds{0});
        if (!waiting || !waiting->has_value()) {
            return;
        }
        log::info("refusing {}: a client is already connected", net::to_string((*waiting)->peer()));
        rejects.add(std::move(**waiting), crypto::RejectReason::Busy);
    }
}

void HostServer::record_wrong_pin(const net::Endpoint& peer) {
    ++m_failed_attempts;
    log::warning(
        "wrong PIN from {} ({} of {})",
        net::to_string(peer),
        m_failed_attempts,
        m_options.max_failed_attempts
    );
    notify(m_events.wrong_pin, peer);
    if (m_failed_attempts < m_options.max_failed_attempts) {
        return;
    }

    // Each lockout doubles the previous one, up to the cap.
    auto lockout = m_options.first_lockout;
    for (int round = 1; round <= m_lockouts && lockout < m_options.max_lockout; ++round) {
        lockout *= 2;
    }
    lockout = std::min(lockout, m_options.max_lockout);
    ++m_lockouts;
    m_failed_attempts = 0;
    m_locked_until = Clock::now() + lockout;
    log::warning("too many wrong PINs: new PIN, refusing connections for {} ms", lockout.count());
    rotate_pin();
}

bool HostServer::locked_out() const {
    return Clock::now() < m_locked_until;
}

void HostServer::rotate_pin() {
    auto fresh = crypto::Pin::generate();
    if (!fresh) {
        log::error("could not generate a new PIN: {}", fresh.error().describe());
        return;
    }
    {
        const std::scoped_lock lock{m_pin_mutex};
        m_pin = *fresh;
    }
    notify(m_events.pin_changed, *fresh);
}

} // namespace viewport::session

// HostServer: construction, the public interface and the session thread. The acceptor thread is
// in host_connections.cpp.

#include "session/host_server.hpp"

#include <chrono>
#include <format>
#include <memory>
#include <mutex>
#include <optional>
#include <stop_token>
#include <string>
#include <thread>
#include <utility>
#include <variant>

#include "common/clock.hpp"
#include "common/error.hpp"
#include "common/log.hpp"
#include "crypto/pin.hpp"
#include "net/endpoint.hpp"
#include "net/tcp.hpp"
#include "protocol/control_messages.hpp"
#include "protocol/stream_stats.hpp"
#include "session/control_channel.hpp"
#include "session/handshake_io.hpp"

namespace viewport::session {

namespace {

void send_or_log(ControlChannel& control, const protocol::ControlMessage& message) {
    if (auto sent = control.send(message); !sent) {
        log::debug("could not send control message: {}", sent.error().describe());
    }
}

} // namespace

HostServer::HostServer(
    const HostServerOptions& options,
    HostServerEvents events,
    net::TcpListener listener,
    crypto::Pin pin
)
    : m_options{options},
      m_events{std::move(events)},
      m_listener{std::move(listener)},
      m_pin{std::move(pin)},
      m_resume{options.resume_grace} {}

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
    HostServer* const raw = server.get();
    server->m_session_thread =
        std::jthread{[raw](const std::stop_token& stop) { raw->session_loop(stop); }};
    server->m_acceptor =
        std::jthread{[raw](const std::stop_token& stop) { raw->accept_loop(stop); }};
    log::info("host listening on port {}", server->port());
    return server;
}

HostServer::~HostServer() {
    // The session thread first: it tells a connected client goodbye.
    m_session_thread.request_stop();
    if (m_session_thread.joinable()) {
        m_session_thread.join();
    }
    m_acceptor.request_stop();
    if (m_acceptor.joinable()) {
        m_acceptor.join();
    }
}

crypto::Pin HostServer::pin() const {
    const std::scoped_lock lock{m_mutex};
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

void HostServer::session_loop(const std::stop_token& stop) {
    while (!stop.stop_requested()) {
        auto session = wait_for_session(stop);
        if (!session) {
            continue;
        }
        const net::Endpoint peer = session->control->peer();
        m_disconnect_requested.store(false, std::memory_order_release);
        const SessionEnd end = run_session(*session, stop);
        finish_session(peer, end);
    }
}

std::optional<EstablishedSession> HostServer::wait_for_session(const std::stop_token& stop) {
    std::unique_lock lock{m_mutex};
    m_handoff_ready.wait_for(lock, stop, net::k_poll_slice, [this] {
        return m_handoff.has_value();
    });
    if (m_handoff) {
        auto session = std::move(*m_handoff);
        m_handoff.reset();
        m_session_running = true;
        m_resume.activate(std::move(session.resume_key), session.control->peer());
        m_bulk_key = std::move(session.bulk_key);
        return session;
    }

    // No session: a lost one may run out of time, or the user may stop waiting for it.
    const std::string client = net::to_string(m_resume.client().address);
    std::optional<std::string> ended;
    if (m_resume.expire(Clock::now())) {
        ended = std::format("{} did not come back in time.", client);
    } else if (
        m_disconnect_requested.exchange(false, std::memory_order_acq_rel) && m_resume.waiting()
    ) {
        m_resume.clear();
        ended = std::format("Stopped waiting for {}.", client);
    }
    lock.unlock();
    if (ended) {
        log::info("{}", *ended);
        if (m_events.client_disconnected) {
            m_events.client_disconnected(*ended);
        }
    }
    return std::nullopt;
}

HostServer::SessionEnd
HostServer::run_session(EstablishedSession& session, const std::stop_token& stop) {
    ControlChannel& control = *session.control;
    const net::Endpoint peer = control.peer();
    {
        const std::scoped_lock lock{m_session_mutex};
        m_active_control = &control;
    }
    log::info(
        "client {} connected{}",
        net::to_string(peer),
        session.credential == crypto::CredentialKind::Resume ? " again (resumed)" : ""
    );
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
    std::optional<SessionEnd> end;
    while (!end) {
        if (stop.stop_requested()) {
            send_or_log(
                control,
                protocol::Disconnect{.reason = protocol::DisconnectReason::HostShuttingDown}
            );
            end = SessionEnd{.ending = Ending::Deliberate, .reason = "The host was closed."};
        } else if (m_disconnect_requested.exchange(false, std::memory_order_acq_rel)) {
            send_or_log(
                control, protocol::Disconnect{.reason = protocol::DisconnectReason::UserRequested}
            );
            end =
                SessionEnd{.ending = Ending::Deliberate, .reason = "The client was disconnected."};
        } else if (takeover_pending()) {
            end = SessionEnd{.ending = Ending::Replaced, .reason = "The client reconnected."};
        } else if (auto message = control.receive(net::k_poll_slice); !message) {
            end = SessionEnd{.ending = Ending::Lost, .reason = message.error().describe()};
        } else if (message->has_value()) {
            last_heard = Clock::now();
            end = handle_message(control, **message);
        } else if (Clock::now() - last_heard > m_options.idle_timeout) {
            end = SessionEnd{.ending = Ending::Lost, .reason = "The client stopped responding."};
        }
    }

    {
        const std::scoped_lock lock{m_session_mutex};
        m_active_control = nullptr; // waits for a send in progress on another thread
    }
    control.close();
    return *end;
}

std::optional<HostServer::SessionEnd>
HostServer::handle_message(ControlChannel& control, const protocol::ControlMessage& message) {
    const auto lost = [](const Error& error) {
        return SessionEnd{.ending = Ending::Lost, .reason = error.describe()};
    };
    if (const auto* ping = std::get_if<protocol::Ping>(&message)) {
        const protocol::Pong pong{
            .sequence = ping->sequence,
            .ping_sent_at_us = ping->sent_at_us,
            .replied_at_us = monotonic_microseconds(),
        };
        if (auto sent = control.send(pong); !sent) {
            return lost(sent.error());
        }
        return std::nullopt;
    }
    if (const auto* request = std::get_if<protocol::StreamRequest>(&message)) {
        if (auto sent = control.send(m_events.configure_stream(*request)); !sent) {
            return lost(sent.error());
        }
        return std::nullopt;
    }
    if (std::holds_alternative<protocol::Disconnect>(message)) {
        return SessionEnd{.ending = Ending::Deliberate, .reason = "The client disconnected."};
    }
    if (std::holds_alternative<protocol::KeyframeRequest>(message)) {
        if (m_events.keyframe_requested) {
            m_events.keyframe_requested();
        }
        return std::nullopt;
    }
    if (const auto* stats = std::get_if<protocol::ClientStats>(&message)) {
        // The client's view of the stream, next to the host's own "stream stats" lines.
        log::info("client stats: {}", protocol::describe(*stats));
        return std::nullopt;
    }
    if (std::holds_alternative<protocol::SecureAttention>(message)) {
        if (m_events.secure_attention) {
            m_events.secure_attention();
        }
        return std::nullopt;
    }
    if (std::holds_alternative<protocol::LockWorkstation>(message)) {
        if (m_events.lock_requested) {
            m_events.lock_requested();
        }
        return std::nullopt;
    }
    if (const auto* chunk = std::get_if<protocol::ClipboardChunk>(&message)) {
        if (m_events.clipboard_received) {
            m_events.clipboard_received(*chunk);
        }
        return std::nullopt;
    }
    log::debug("ignoring control message type {}", message.index());
    return std::nullopt;
}

bool HostServer::takeover_pending() {
    const std::scoped_lock lock{m_mutex};
    return m_handoff.has_value();
}

void HostServer::finish_session(const net::Endpoint& peer, const SessionEnd& end) {
    const std::string client = net::to_string(peer);
    {
        const std::scoped_lock lock{m_mutex};
        m_session_running = false;
        m_bulk_key.reset();
        if (end.ending == Ending::Lost) {
            m_resume.suspend(Clock::now());
        } else if (end.ending == Ending::Deliberate) {
            m_resume.clear();
        }
    }
    switch (end.ending) {
        case Ending::Deliberate:
            log::info("client {} disconnected: {}", client, end.reason);
            if (m_events.client_disconnected) {
                m_events.client_disconnected(end.reason);
            }
            break;
        case Ending::Lost:
            log::info(
                "client {} lost ({}); waiting up to {} min for it to come back",
                client,
                end.reason,
                std::chrono::duration_cast<std::chrono::minutes>(m_options.resume_grace).count()
            );
            if (m_events.client_lost) {
                m_events.client_lost(peer);
            }
            break;
        case Ending::Replaced:
            // The resumed session starts next and reports itself as connected.
            log::info("client {} replaced by its resumed connection", client);
            break;
    }
}

} // namespace viewport::session

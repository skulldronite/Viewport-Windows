#include "session/client_session.hpp"

#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <variant>

#include "common/clock.hpp"
#include "common/error.hpp"
#include "common/log.hpp"
#include "crypto/credential.hpp"
#include "crypto/secure_channel.hpp"
#include "net/tcp.hpp"
#include "protocol/control_messages.hpp"
#include "session/control_channel.hpp"
#include "session/handshake_io.hpp"

namespace viewport::session {

namespace {

using Clock = std::chrono::steady_clock;

[[nodiscard]] std::string_view describe_host_disconnect(protocol::DisconnectReason reason) {
    switch (reason) {
        case protocol::DisconnectReason::UserRequested:
            return "The host ended the session.";
        case protocol::DisconnectReason::HostShuttingDown:
            return "The host was closed.";
        case protocol::DisconnectReason::ProtocolError:
            return "The host reported a communication error.";
        case protocol::DisconnectReason::Timeout:
            return "The host timed out the session.";
    }
    return "The host ended the session.";
}

[[nodiscard]] std::string describe_failure(const Error& error) {
    if (error.kind() == ErrorKind::Closed) {
        return "The connection to the host was lost.";
    }
    return error.describe();
}

} // namespace

ClientSession::ClientSession(EstablishedSession session, ClientSessionEvents events)
    : m_session{std::move(session)},
      m_events{std::move(events)},
      m_host{m_session.control->peer()} {}

Result<std::unique_ptr<ClientSession>> ClientSession::connect(
    const net::Endpoint& host,
    crypto::Credential credential,
    const protocol::StreamRequest& request,
    ClientSessionEvents events,
    std::chrono::milliseconds connect_timeout
) {
    auto established = connect_to_host(host, std::move(credential), connect_timeout);
    if (!established) {
        return std::unexpected{std::move(established.error())};
    }
    if (auto sent = established->control->send(request); !sent) {
        return std::unexpected{std::move(sent.error())};
    }

    // Private constructor, so std::make_unique cannot be used.
    std::unique_ptr<ClientSession> session{
        new ClientSession{std::move(*established), std::move(events)}
    };
    session->m_thread =
        std::jthread{[raw = session.get()](const std::stop_token& stop) { raw->run(stop); }};
    log::info("connected to host {}", net::to_string(host));
    return session;
}

ClientSession::~ClientSession() {
    m_thread.request_stop();
    if (m_thread.joinable()) {
        m_thread.join();
    }
}

Status ClientSession::send(const protocol::ControlMessage& message) const {
    return m_session.control->send(message);
}

Result<std::unique_ptr<ControlChannel>> ClientSession::open_bulk() const {
    auto established = connect_to_host(
        m_host, crypto::Credential::from_bulk_key(m_session.bulk_key), k_default_connect_timeout
    );
    if (!established) {
        return std::unexpected{std::move(established.error())};
    }
    return std::move(established->control);
}

std::chrono::microseconds ClientSession::round_trip_time() const noexcept {
    return std::chrono::microseconds{m_round_trip_us.load(std::memory_order_relaxed)};
}

ClientSession::DatagramKeys ClientSession::take_datagram_keys() noexcept {
    return DatagramKeys{
        .send = std::move(m_session.send_datagram_key),
        .receive = std::move(m_session.receive_datagram_key),
    };
}

crypto::Key ClientSession::take_resume_key() noexcept {
    return std::move(m_session.resume_key);
}

void ClientSession::run(const std::stop_token& stop) {
    ControlChannel& control = *m_session.control;
    auto last_heard = Clock::now();
    auto next_ping = Clock::now();
    std::optional<Ending> end;
    while (!end) {
        if (stop.stop_requested()) {
            const protocol::Disconnect goodbye{.reason = protocol::DisconnectReason::UserRequested};
            if (auto sent = control.send(goodbye); !sent) {
                log::debug("could not say goodbye: {}", sent.error().describe());
            }
            end = Ending{.reason = "You disconnected.", .resumable = false};
            break;
        }

        if (Clock::now() >= next_ping) {
            const protocol::Ping ping{
                .sequence = m_ping_sequence++,
                .sent_at_us = monotonic_microseconds(),
            };
            if (auto sent = control.send(ping); !sent) {
                end = Ending{.reason = describe_failure(sent.error()), .resumable = true};
                break;
            }
            next_ping = Clock::now() + k_ping_interval;
        }

        auto message = control.receive(net::k_poll_slice);
        if (!message) {
            end = Ending{.reason = describe_failure(message.error()), .resumable = true};
        } else if (message->has_value()) {
            last_heard = Clock::now();
            end = handle_message(**message);
        } else if (Clock::now() - last_heard > k_host_silence_limit) {
            end = Ending{.reason = "The host stopped responding.", .resumable = true};
        }
    }

    control.close();
    log::info("session ended: {}{}", end->reason, end->resumable ? " (can be resumed)" : "");
    if (m_events.disconnected) {
        m_events.disconnected(end->reason, end->resumable);
    }
}

std::optional<ClientSession::Ending>
ClientSession::handle_message(const protocol::ControlMessage& message) {
    if (const auto* pong = std::get_if<protocol::Pong>(&message)) {
        const std::uint64_t now = monotonic_microseconds();
        if (now >= pong->ping_sent_at_us) {
            m_round_trip_us.store(
                static_cast<std::int64_t>(now - pong->ping_sent_at_us), std::memory_order_relaxed
            );
        }
        return std::nullopt;
    }
    if (const auto* started = std::get_if<protocol::StreamStarted>(&message)) {
        if (m_events.stream_started) {
            m_events.stream_started(*started);
        }
        return std::nullopt;
    }
    if (const auto* ping = std::get_if<protocol::Ping>(&message)) {
        const protocol::Pong pong{
            .sequence = ping->sequence,
            .ping_sent_at_us = ping->sent_at_us,
            .replied_at_us = monotonic_microseconds(),
        };
        if (auto sent = m_session.control->send(pong); !sent) {
            return Ending{.reason = describe_failure(sent.error()), .resumable = true};
        }
        return std::nullopt;
    }
    if (const auto* goodbye = std::get_if<protocol::Disconnect>(&message)) {
        return Ending{
            .reason = std::string{describe_host_disconnect(goodbye->reason)},
            .resumable = false,
        };
    }
    if (const auto* cursor = std::get_if<protocol::CursorShape>(&message)) {
        if (m_events.cursor_shape) {
            m_events.cursor_shape(*cursor);
        }
        return std::nullopt;
    }
    if (const auto* visibility = std::get_if<protocol::CursorVisibility>(&message)) {
        if (m_events.cursor_visibility) {
            m_events.cursor_visibility(visibility->visible);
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

} // namespace viewport::session

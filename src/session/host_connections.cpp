// HostServer, acceptor thread: new connections, their handshakes, PINs and lockouts.
//
// Refusals (busy, locked out, not waiting for a resume) are decided after the ClientHello has
// been read, so no unread data is left when the connection closes and the refusal arrives intact.

#include <algorithm>
#include <chrono>
#include <optional>
#include <thread>
#include <utility>

#include "common/error.hpp"
#include "common/log.hpp"
#include "crypto/credential.hpp"
#include "crypto/handshake.hpp"
#include "crypto/handshake_messages.hpp"
#include "crypto/pin.hpp"
#include "net/endpoint.hpp"
#include "net/tcp.hpp"
#include "session/handshake_io.hpp"
#include "session/host_server.hpp"

namespace viewport::session {

void HostServer::accept_loop(const std::stop_token& stop) {
    while (!stop.stop_requested()) {
        auto accepted = m_listener.accept(net::k_poll_slice);
        if (!accepted) {
            log::error("accept failed: {}", accepted.error().describe());
            std::this_thread::sleep_for(net::k_poll_slice);
            continue;
        }
        if (accepted->has_value()) {
            handle_connection(std::move(**accepted));
        }
    }
}

void HostServer::handle_connection(net::TcpConnection connection) {
    const net::Endpoint peer = connection.peer();
    std::optional<crypto::CredentialKind> asked;
    auto established =
        accept_client(std::move(connection), [this, &asked](crypto::CredentialKind kind) {
            asked = kind;
            return choose_credential(kind);
        });
    if (!established) {
        // Only PINs can be guessed, so only wrong PINs count toward the lockout.
        if (established.error().kind() == ErrorKind::Authentication
            && asked == crypto::CredentialKind::Pin) {
            record_wrong_attempt(peer);
        } else {
            log::info(
                "handshake with {} failed: {}", net::to_string(peer), established.error().describe()
            );
        }
        return;
    }
    if (established->credential != crypto::CredentialKind::Bulk) {
        hand_over(std::move(*established));
    } else if (m_events.bulk_connected) {
        m_events.bulk_connected(std::move(established->control));
    }
}

CredentialChoice HostServer::choose_credential(crypto::CredentialKind kind) {
    const std::scoped_lock lock{m_mutex};
    // A resume key cannot be guessed, so a PIN lockout does not stop a client coming back.
    if (kind == crypto::CredentialKind::Resume) {
        if (auto credential = m_resume.resume_credential(Clock::now())) {
            return std::move(*credential);
        }
        return std::unexpected{crypto::RejectReason::ResumeUnavailable};
    }
    // Its key, too, cannot be guessed, and only a running session has one.
    if (kind == crypto::CredentialKind::Bulk) {
        if (m_session_running && m_bulk_key) {
            return crypto::Credential::from_bulk_key(*m_bulk_key);
        }
        return std::unexpected{crypto::RejectReason::ResumeUnavailable};
    }
    if (Clock::now() < m_locked_until) {
        return std::unexpected{crypto::RejectReason::LockedOut};
    }
    if (m_session_running || m_handoff) {
        return std::unexpected{crypto::RejectReason::Busy};
    }
    return crypto::Credential::from_pin(m_pin);
}

void HostServer::hand_over(EstablishedSession session) {
    const bool by_pin = session.credential == crypto::CredentialKind::Pin;
    const net::Endpoint peer = session.control->peer();
    {
        const std::scoped_lock lock{m_mutex};
        if (by_pin && (m_session_running || m_handoff)) {
            // Another session started while this handshake ran: one client at a time.
            log::info("closing {}: another client connected first", net::to_string(peer));
            session.control->shutdown();
            return;
        }
        m_failed_attempts = 0;
        m_lockouts = 0;
        m_handoff = std::move(session);
    }
    m_handoff_ready.notify_all();
    if (by_pin) {
        rotate_pin(); // the PIN that was just used can never be used again
    }
}

void HostServer::record_wrong_attempt(const net::Endpoint& peer) {
    int failures = 0;
    std::optional<std::chrono::milliseconds> lockout;
    {
        const std::scoped_lock lock{m_mutex};
        failures = ++m_failed_attempts;
        if (m_failed_attempts >= m_options.max_failed_attempts) {
            // Each lockout doubles the previous one, up to the cap.
            auto length = m_options.first_lockout;
            for (int round = 1; round <= m_lockouts && length < m_options.max_lockout; ++round) {
                length *= 2;
            }
            length = std::min(length, m_options.max_lockout);
            ++m_lockouts;
            m_failed_attempts = 0;
            m_locked_until = Clock::now() + length;
            lockout = length;
        }
    }
    log::warning(
        "wrong PIN from {} ({} of {})",
        net::to_string(peer),
        failures,
        m_options.max_failed_attempts
    );
    if (m_events.wrong_pin) {
        m_events.wrong_pin(peer);
    }
    if (lockout) {
        log::warning(
            "too many wrong PINs: new PIN, refusing connections for {} ms", lockout->count()
        );
        rotate_pin();
    }
}

void HostServer::rotate_pin() {
    auto fresh = crypto::Pin::generate();
    if (!fresh) {
        log::error("could not generate a new PIN: {}", fresh.error().describe());
        return;
    }
    {
        const std::scoped_lock lock{m_mutex};
        m_pin = *fresh;
    }
    if (m_events.pin_changed) {
        m_events.pin_changed(*fresh);
    }
}

} // namespace viewport::session

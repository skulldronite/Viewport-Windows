// Runs the handshake over a TCP connection, one handshake message per frame.

#pragma once

#include <chrono>
#include <expected>
#include <functional>
#include <memory>

#include "common/error.hpp"
#include "crypto/credential.hpp"
#include "crypto/handshake_messages.hpp"
#include "crypto/secure_channel.hpp"
#include "net/endpoint.hpp"
#include "net/tcp.hpp"
#include "session/control_channel.hpp"

namespace viewport::session {

/// The whole handshake must finish within this time, or the connection is dropped.
inline constexpr std::chrono::seconds k_handshake_timeout{10};

/// An authenticated session, seen from one side.
struct EstablishedSession {
    std::unique_ptr<ControlChannel> control;
    crypto::Key send_datagram_key;    ///< Seals datagrams this side sends.
    crypto::Key receive_datagram_key; ///< Opens datagrams this side receives.
    crypto::Key resume_key;           ///< Opens the next session if this one's connection drops.
    crypto::Key bulk_key;             ///< Opens this session's bulk connection.
    crypto::CredentialKind credential = crypto::CredentialKind::Pin; ///< How it was opened.
};

/// The host's answer to a ClientHello: the credential of the kind the client named, or the
/// reason to refuse it (for example busy, or not waiting for anyone to resume).
using CredentialChoice = std::expected<crypto::Credential, crypto::RejectReason>;
using CredentialSource = std::function<CredentialChoice(crypto::CredentialKind)>;

/// Client: connects to the host and proves knowledge of `credential`. Errors are
/// user-presentable (wrong PIN, host busy, timeout, version mismatch, not waiting).
[[nodiscard]] Result<EstablishedSession> connect_to_host(
    const net::Endpoint& host,
    crypto::Credential credential,
    std::chrono::milliseconds connect_timeout
);

/// Host: runs the handshake on an accepted connection, answering with what `choose` returns
/// for the credential kind the client asks for. On failure the matching Reject has already
/// been sent. ErrorKind::Authentication: the client used a wrong PIN or resume key;
/// ErrorKind::Refused: `choose` refused.
[[nodiscard]] Result<EstablishedSession>
accept_client(net::TcpConnection connection, const CredentialSource& choose);

} // namespace viewport::session

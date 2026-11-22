// Runs the PIN handshake over a TCP connection, one handshake message per frame.

#pragma once

#include <chrono>
#include <memory>

#include "common/error.hpp"
#include "crypto/handshake_messages.hpp"
#include "crypto/pin.hpp"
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
};

/// Client: connects to the host and proves knowledge of the PIN. Errors are user-presentable
/// (wrong PIN, host busy, timeout, version mismatch).
[[nodiscard]] Result<EstablishedSession> connect_to_host(
    const net::Endpoint& host, const crypto::Pin& pin, std::chrono::milliseconds connect_timeout
);

/// Host: runs the handshake on an accepted connection. On failure the matching Reject has
/// already been sent; ErrorKind::Authentication means the client used a wrong PIN.
[[nodiscard]] Result<EstablishedSession>
accept_client(net::TcpConnection connection, const crypto::Pin& pin);

/// Host: answers the client's hello with a rejection (e.g. Busy, LockedOut), then closes.
void reject_client(const net::TcpConnection& connection, crypto::RejectReason reason);

} // namespace viewport::session

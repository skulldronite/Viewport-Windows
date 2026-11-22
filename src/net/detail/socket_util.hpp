// Socket helpers shared by the TCP and UDP wrappers. Internal to viewport::net.

#pragma once

#include <winsock2.h>

#include <chrono>
#include <string_view>

#include "common/error.hpp"
#include "net/endpoint.hpp"

namespace viewport::net::detail {

/// Maps a Winsock error code to an Error: connection loss becomes ErrorKind::Closed, timeouts
/// ErrorKind::Timeout, everything else ErrorKind::Win32.
[[nodiscard]] Error socket_error(std::string_view context, int code);

/// socket_error() with WSAGetLastError(). Call immediately after the failing call.
[[nodiscard]] Error last_socket_error(std::string_view context);

/// Waits until `events` (POLLRDNORM / POLLWRNORM) are signalled. Returns the signalled events,
/// or 0 on timeout. Errors and hang-ups are reported in the returned events too.
[[nodiscard]] Result<short>
poll_one(SOCKET socket, short events, std::chrono::milliseconds timeout);

/// True if `events` (as returned by poll_one) contains any bit of `mask`. WSAPoll's flags are
/// signed shorts, so the test is done in unsigned arithmetic.
[[nodiscard]] constexpr bool has_any_event(short events, short mask) noexcept {
    return (static_cast<unsigned>(events) & static_cast<unsigned>(mask)) != 0U;
}

[[nodiscard]] Status set_blocking(SOCKET socket, bool blocking);

/// Binds with SO_EXCLUSIVEADDRUSE so no other process can bind the same port.
[[nodiscard]] Status bind_exclusive(SOCKET socket, const Endpoint& endpoint);

/// The port the socket is bound to (useful after binding port 0).
[[nodiscard]] Result<std::uint16_t> bound_port(SOCKET socket);

/// Converts a timeout to the int milliseconds WSAPoll expects, clamped to [0, INT_MAX].
[[nodiscard]] int poll_timeout(std::chrono::milliseconds timeout) noexcept;

} // namespace viewport::net::detail

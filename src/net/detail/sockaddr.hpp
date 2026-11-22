// Conversions between Endpoint and Winsock address structures. Internal to viewport::net.

#pragma once

#include <winsock2.h>
#include <ws2tcpip.h>

#include <optional>

#include "net/endpoint.hpp"

namespace viewport::net::detail {

[[nodiscard]] sockaddr_in to_sockaddr(const Endpoint& endpoint) noexcept;

[[nodiscard]] Endpoint from_sockaddr(const sockaddr_in& address) noexcept;

/// std::nullopt unless the SOCKET_ADDRESS holds an IPv4 address.
[[nodiscard]] std::optional<Endpoint> from_socket_address(const SOCKET_ADDRESS& address) noexcept;

} // namespace viewport::net::detail

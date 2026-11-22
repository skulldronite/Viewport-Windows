#include "net/detail/sockaddr.hpp"

#include <winsock2.h>
#include <ws2tcpip.h>

#include <array>
#include <bit>
#include <cstdint>
#include <optional>
#include <utility>

#include "net/endpoint.hpp"

namespace viewport::net::detail {

namespace {

using Octets = std::array<std::uint8_t, 4>;

// in_addr is a C union of byte/word/dword views; bit_cast reads it without touching a member.
static_assert(sizeof(in_addr) == sizeof(Octets));

} // namespace

sockaddr_in to_sockaddr(const Endpoint& endpoint) noexcept {
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(endpoint.port);
    address.sin_addr = std::bit_cast<in_addr>(endpoint.address.octets);
    return address;
}

Endpoint from_sockaddr(const sockaddr_in& address) noexcept {
    return Endpoint{
        .address = Ipv4Address{.octets = std::bit_cast<Octets>(address.sin_addr)},
        .port = ntohs(address.sin_port),
    };
}

std::optional<Endpoint> from_socket_address(const SOCKET_ADDRESS& address) noexcept {
    if (address.lpSockaddr == nullptr || address.lpSockaddr->sa_family != AF_INET
        || std::cmp_less(address.iSockaddrLength, sizeof(sockaddr_in))) {
        return std::nullopt;
    }
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): family checked to be AF_INET.
    return from_sockaddr(*reinterpret_cast<const sockaddr_in*>(address.lpSockaddr));
}

} // namespace viewport::net::detail

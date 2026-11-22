#include "net/udp.hpp"

#include <winsock2.h>
#include <ws2tcpip.h>

#include <mswsock.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <optional>
#include <span>
#include <utility>

#include <wil/resource.h>

#include "common/error.hpp"
#include "net/detail/sockaddr.hpp"
#include "net/detail/socket_util.hpp"
#include "net/endpoint.hpp"

namespace viewport::net {

namespace {

constexpr auto k_max_datagram = static_cast<std::size_t>(std::numeric_limits<int>::max());

/// Turns off WSAECONNRESET / WSAENETRESET reports caused by ICMP errors for earlier sends.
[[nodiscard]] Status disable_icmp_resets(SOCKET socket) {
    for (const DWORD code :
         {static_cast<DWORD>(SIO_UDP_CONNRESET), static_cast<DWORD>(SIO_UDP_NETRESET)}) {
        BOOL report = FALSE;
        DWORD returned = 0;
        if (WSAIoctl(socket, code, &report, sizeof(report), nullptr, 0, &returned, nullptr, nullptr)
            == SOCKET_ERROR) {
            return std::unexpected{detail::last_socket_error("WSAIoctl(SIO_UDP_*RESET)")};
        }
    }
    return {};
}

[[nodiscard]] Status set_int_option(SOCKET socket, int name, int value) {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): setsockopt takes char*.
    const auto* option = reinterpret_cast<const char*>(&value);
    if (setsockopt(socket, SOL_SOCKET, name, option, sizeof(value)) == SOCKET_ERROR) {
        return std::unexpected{detail::last_socket_error("setsockopt(buffer size)")};
    }
    return {};
}

} // namespace

UdpSocket::UdpSocket(wil::unique_socket socket, std::uint16_t port) noexcept
    : m_socket{std::move(socket)}, m_port{port} {}

Result<UdpSocket> UdpSocket::bind(BindScope scope, std::uint16_t port) {
    wil::unique_socket socket{::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP)};
    if (!socket) {
        return std::unexpected{detail::last_socket_error("socket(UDP)")};
    }
    if (auto status = disable_icmp_resets(socket.get()); !status) {
        return std::unexpected{std::move(status.error())};
    }
    const Endpoint local{.address = bind_address(scope), .port = port};
    if (auto status = detail::bind_exclusive(socket.get(), local); !status) {
        return std::unexpected{std::move(status.error())};
    }
    auto bound = detail::bound_port(socket.get());
    if (!bound) {
        return std::unexpected{std::move(bound.error())};
    }
    return UdpSocket{std::move(socket), *bound};
}

Status UdpSocket::send_to(const Endpoint& destination, std::span<const std::byte> datagram) const {
    if (datagram.size() > k_max_datagram) {
        return make_unexpected(ErrorKind::InvalidArgument, "datagram is too large");
    }
    const sockaddr_in address = detail::to_sockaddr(destination);
    // NOLINTBEGIN(cppcoreguidelines-pro-type-reinterpret-cast): Winsock's char*/sockaddr idiom.
    const auto* data = reinterpret_cast<const char*>(datagram.data());
    const auto* generic = reinterpret_cast<const sockaddr*>(&address);
    // NOLINTEND(cppcoreguidelines-pro-type-reinterpret-cast)
    const int length = static_cast<int>(datagram.size());
    if (::sendto(m_socket.get(), data, length, 0, generic, sizeof(address)) == SOCKET_ERROR) {
        return std::unexpected{detail::last_socket_error("sendto")};
    }
    return {};
}

Result<std::optional<UdpSocket::Received>>
UdpSocket::receive_from(std::span<std::byte> buffer, std::chrono::milliseconds timeout) const {
    auto events = detail::poll_one(m_socket.get(), POLLRDNORM, timeout);
    if (!events) {
        return std::unexpected{std::move(events.error())};
    }
    if (*events == 0) {
        return std::optional<Received>{};
    }

    sockaddr_in address{};
    int address_size = sizeof(address);
    const int capacity = static_cast<int>(std::min(buffer.size(), k_max_datagram));
    // NOLINTBEGIN(cppcoreguidelines-pro-type-reinterpret-cast): Winsock's char*/sockaddr idiom.
    auto* data = reinterpret_cast<char*>(buffer.data());
    auto* generic = reinterpret_cast<sockaddr*>(&address);
    // NOLINTEND(cppcoreguidelines-pro-type-reinterpret-cast)
    const int received = ::recvfrom(m_socket.get(), data, capacity, 0, generic, &address_size);
    if (received == SOCKET_ERROR) {
        const int code = WSAGetLastError();
        if (code == WSAEMSGSIZE || code == WSAECONNRESET || code == WSAENETRESET) {
            return std::optional<Received>{}; // oversized or stale-ICMP: drop and carry on
        }
        return std::unexpected{detail::socket_error("recvfrom", code)};
    }
    return std::optional{Received{
        .from = detail::from_sockaddr(address),
        .size = static_cast<std::size_t>(received),
    }};
}

Status UdpSocket::set_buffer_sizes(int receive_bytes, int send_bytes) const {
    if (auto status = set_int_option(m_socket.get(), SO_RCVBUF, receive_bytes); !status) {
        return status;
    }
    return set_int_option(m_socket.get(), SO_SNDBUF, send_bytes);
}

} // namespace viewport::net

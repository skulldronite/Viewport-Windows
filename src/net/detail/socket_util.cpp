#include "net/detail/socket_util.hpp"

#include <winsock2.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <format>
#include <limits>
#include <string_view>

#include "common/error.hpp"
#include "net/detail/sockaddr.hpp"
#include "net/endpoint.hpp"

namespace viewport::net::detail {

Error socket_error(std::string_view context, int code) {
    switch (code) {
        case WSAECONNRESET:
        case WSAECONNABORTED:
        case WSAESHUTDOWN:
        case WSAENOTCONN:
        case WSAENETRESET:
            return Error{
                ErrorKind::Closed, std::format("{}: the connection was closed", context), code
            };
        case WSAETIMEDOUT:
            return Error{ErrorKind::Timeout, std::format("{}: timed out", context), code};
        default:
            return win32_error(context, static_cast<std::uint32_t>(code));
    }
}

Error last_socket_error(std::string_view context) {
    return socket_error(context, WSAGetLastError());
}

int poll_timeout(std::chrono::milliseconds timeout) noexcept {
    constexpr auto k_max = std::chrono::milliseconds{std::numeric_limits<int>::max()};
    return static_cast<int>(std::clamp(timeout, std::chrono::milliseconds{0}, k_max).count());
}

Result<short> poll_one(SOCKET socket, short events, std::chrono::milliseconds timeout) {
    WSAPOLLFD descriptor{.fd = socket, .events = events, .revents = 0};
    const int result = WSAPoll(&descriptor, 1, poll_timeout(timeout));
    if (result == SOCKET_ERROR) {
        return std::unexpected{last_socket_error("WSAPoll")};
    }
    return result == 0 ? short{0} : descriptor.revents;
}

Status set_blocking(SOCKET socket, bool blocking) {
    u_long non_blocking = blocking ? 0U : 1U;
    if (ioctlsocket(socket, FIONBIO, &non_blocking) == SOCKET_ERROR) {
        return std::unexpected{last_socket_error("ioctlsocket(FIONBIO)")};
    }
    return {};
}

Status bind_exclusive(SOCKET socket, const Endpoint& endpoint) {
    const BOOL exclusive = TRUE;
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): setsockopt takes char*.
    const auto* option = reinterpret_cast<const char*>(&exclusive);
    if (setsockopt(socket, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, option, sizeof(exclusive))
        == SOCKET_ERROR) {
        return std::unexpected{last_socket_error("setsockopt(SO_EXCLUSIVEADDRUSE)")};
    }
    const sockaddr_in address = to_sockaddr(endpoint);
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): Winsock's sockaddr idiom.
    const auto* generic = reinterpret_cast<const sockaddr*>(&address);
    if (bind(socket, generic, sizeof(address)) == SOCKET_ERROR) {
        return std::unexpected{last_socket_error(std::format("bind({})", to_string(endpoint)))};
    }
    return {};
}

Result<std::uint16_t> bound_port(SOCKET socket) {
    sockaddr_in address{};
    int size = sizeof(address);
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): Winsock's sockaddr idiom.
    if (getsockname(socket, reinterpret_cast<sockaddr*>(&address), &size) == SOCKET_ERROR) {
        return std::unexpected{last_socket_error("getsockname")};
    }
    return from_sockaddr(address).port;
}

} // namespace viewport::net::detail

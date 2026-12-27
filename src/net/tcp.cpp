#include "net/tcp.hpp"

#include <winsock2.h>
#include <ws2tcpip.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <format>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include <wil/resource.h>

#include "common/byte_io.hpp"
#include "common/error.hpp"
#include "net/detail/sockaddr.hpp"
#include "net/detail/socket_util.hpp"
#include "net/endpoint.hpp"

namespace viewport::net {

namespace {

using Clock = std::chrono::steady_clock;

constexpr std::size_t k_length_prefix_size = sizeof(std::uint32_t);
constexpr int k_listen_backlog = 4;
constexpr auto k_max_chunk = static_cast<std::size_t>(std::numeric_limits<int>::max());
constexpr short k_closed_events = POLLERR | POLLHUP;
/// A send that makes no progress for this long fails: the peer is gone, and whoever waits to
/// send next (a heartbeat, the session's end) must not wait until TCP itself gives up.
constexpr DWORD k_send_stall_ms = 5000;

template <typename T>
[[nodiscard]] Status
set_option(SOCKET socket, int level, int name, const T& value, const char* context) {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): setsockopt takes char*.
    const auto* option = reinterpret_cast<const char*>(&value);
    if (setsockopt(socket, level, name, option, sizeof(value)) == SOCKET_ERROR) {
        return std::unexpected{detail::last_socket_error(context)};
    }
    return {};
}

[[nodiscard]] Status set_connection_options(SOCKET socket) {
    const BOOL no_delay = TRUE;
    if (auto set =
            set_option(socket, IPPROTO_TCP, TCP_NODELAY, no_delay, "setsockopt(TCP_NODELAY)");
        !set) {
        return set;
    }
    return set_option(socket, SOL_SOCKET, SO_SNDTIMEO, k_send_stall_ms, "setsockopt(SO_SNDTIMEO)");
}
[[nodiscard]] Result<wil::unique_socket> new_tcp_socket() {
    wil::unique_socket socket{::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP)};
    if (!socket) {
        return std::unexpected{detail::last_socket_error("socket(TCP)")};
    }
    return socket;
}

[[nodiscard]] std::chrono::milliseconds remaining(Clock::time_point deadline) {
    return std::chrono::duration_cast<std::chrono::milliseconds>(deadline - Clock::now());
}

/// Completes a non-blocking connect: waits for writability, then reads the outcome.
[[nodiscard]] Status finish_connect(SOCKET socket, std::chrono::milliseconds timeout) {
    auto events = detail::poll_one(socket, POLLWRNORM, timeout);
    if (!events) {
        return std::unexpected{std::move(events.error())};
    }
    if (*events == 0) {
        return make_unexpected(ErrorKind::Timeout, "The host did not answer in time.");
    }
    int error = 0;
    int size = sizeof(error);
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): getsockopt takes char*.
    if (getsockopt(socket, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&error), &size)
        == SOCKET_ERROR) {
        return std::unexpected{detail::last_socket_error("getsockopt(SO_ERROR)")};
    }
    if (error != 0) {
        return std::unexpected{detail::socket_error("connect", error)};
    }
    return {};
}

} // namespace

// --- TcpConnection ----------------------------------------------------------------------------

TcpConnection::TcpConnection(wil::unique_socket socket, const Endpoint& peer)
    : m_socket{std::move(socket)},
      m_peer{peer},
      m_cancelled{std::make_unique<std::atomic<bool>>(false)} {}

Result<TcpConnection>
TcpConnection::connect(const Endpoint& endpoint, std::chrono::milliseconds timeout) {
    auto socket = new_tcp_socket();
    if (!socket) {
        return std::unexpected{std::move(socket.error())};
    }
    if (auto status = detail::set_blocking(socket->get(), false); !status) {
        return std::unexpected{std::move(status.error())};
    }

    const sockaddr_in address = detail::to_sockaddr(endpoint);
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): Winsock's sockaddr idiom.
    const auto* generic = reinterpret_cast<const sockaddr*>(&address);
    if (::connect(socket->get(), generic, sizeof(address)) == SOCKET_ERROR) {
        if (WSAGetLastError() != WSAEWOULDBLOCK) {
            return std::unexpected{detail::last_socket_error("connect")};
        }
        if (auto status = finish_connect(socket->get(), timeout); !status) {
            return std::unexpected{std::move(status.error())};
        }
    }

    if (auto status = detail::set_blocking(socket->get(), true); !status) {
        return std::unexpected{std::move(status.error())};
    }
    if (auto status = set_connection_options(socket->get()); !status) {
        return std::unexpected{std::move(status.error())};
    }
    return TcpConnection{std::move(*socket), endpoint};
}

Result<bool> TcpConnection::wait_readable(std::chrono::milliseconds timeout) const {
    const auto deadline = Clock::now() + timeout;
    while (true) {
        if (m_cancelled->load(std::memory_order_acquire)) {
            return make_unexpected(ErrorKind::Closed, "the connection was shut down");
        }
        const auto slice =
            std::clamp(remaining(deadline), std::chrono::milliseconds{0}, k_poll_slice);
        auto events = detail::poll_one(m_socket.get(), POLLRDNORM, slice);
        if (!events) {
            return std::unexpected{std::move(events.error())};
        }
        if (detail::has_any_event(*events, POLLRDNORM | k_closed_events)) {
            return true;
        }
        if (Clock::now() >= deadline) {
            return false;
        }
    }
}

Status TcpConnection::send_frame(std::span<const std::byte> payload) const {
    if (payload.size() > std::numeric_limits<std::uint32_t>::max()) {
        return make_unexpected(ErrorKind::InvalidArgument, "frame is too large");
    }
    ByteWriter frame{k_length_prefix_size + payload.size()};
    frame.write(static_cast<std::uint32_t>(payload.size()));
    frame.write_bytes(payload);
    return send_all(frame.view());
}

Result<std::vector<std::byte>> TcpConnection::receive_frame(std::size_t max_size) const {
    const auto deadline = Clock::now() + k_frame_deadline;
    std::array<std::byte, k_length_prefix_size> prefix{};
    if (auto status = receive_exact(prefix, deadline); !status) {
        return std::unexpected{std::move(status.error())};
    }
    ByteReader reader{prefix};
    const std::uint32_t size = reader.read<std::uint32_t>().value_or(0);
    if (size > max_size) {
        return make_unexpected(
            ErrorKind::Protocol, std::format("peer announced a {}-byte frame", size)
        );
    }
    std::vector<std::byte> payload(size);
    if (auto status = receive_exact(payload, deadline); !status) {
        return std::unexpected{std::move(status.error())};
    }
    return payload;
}

void TcpConnection::shutdown() const noexcept {
    m_cancelled->store(true, std::memory_order_release);
    ::shutdown(m_socket.get(), SD_BOTH); // also tells the peer we are gone
}

void TcpConnection::close_gracefully(std::chrono::milliseconds timeout) const {
    constexpr std::size_t k_drain_chunk = 512;
    ::shutdown(m_socket.get(), SD_SEND);
    const auto deadline = Clock::now() + timeout;
    std::array<char, k_drain_chunk> sink{};
    while (true) {
        const auto wait = remaining(deadline);
        if (wait.count() <= 0) {
            return;
        }
        auto events = detail::poll_one(m_socket.get(), POLLRDNORM, wait);
        if (!events || *events == 0) {
            return;
        }
        if (::recv(m_socket.get(), sink.data(), static_cast<int>(sink.size()), 0) <= 0) {
            return; // the peer closed too (or the connection failed): done
        }
    }
}

Status TcpConnection::send_all(std::span<const std::byte> bytes) const {
    while (!bytes.empty()) {
        const std::size_t chunk = std::min(bytes.size(), k_max_chunk);
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): send takes const char*.
        const auto* data = reinterpret_cast<const char*>(bytes.data());
        const int sent = ::send(m_socket.get(), data, static_cast<int>(chunk), 0);
        if (sent == SOCKET_ERROR) {
            return std::unexpected{detail::last_socket_error("send")};
        }
        bytes = bytes.subspan(static_cast<std::size_t>(sent));
    }
    return {};
}

Status TcpConnection::receive_exact(std::span<std::byte> bytes, Clock::time_point deadline) const {
    while (!bytes.empty()) {
        const auto wait = remaining(deadline);
        if (wait.count() <= 0) {
            return make_unexpected(ErrorKind::Timeout, "the peer stalled in the middle of a frame");
        }
        auto readable = wait_readable(wait);
        if (!readable) {
            return std::unexpected{std::move(readable.error())};
        }
        if (!*readable) {
            continue; // re-check the deadline
        }
        const std::size_t chunk = std::min(bytes.size(), k_max_chunk);
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): recv takes char*.
        auto* data = reinterpret_cast<char*>(bytes.data());
        const int received = ::recv(m_socket.get(), data, static_cast<int>(chunk), 0);
        if (received == 0) {
            return make_unexpected(ErrorKind::Closed, "the peer closed the connection");
        }
        if (received == SOCKET_ERROR) {
            return std::unexpected{detail::last_socket_error("recv")};
        }
        bytes = bytes.subspan(static_cast<std::size_t>(received));
    }
    return {};
}

// --- TcpListener ------------------------------------------------------------------------------

TcpListener::TcpListener(wil::unique_socket socket, std::uint16_t port) noexcept
    : m_socket{std::move(socket)}, m_port{port} {}

Result<TcpListener> TcpListener::listen(BindScope scope, std::uint16_t port) {
    auto socket = new_tcp_socket();
    if (!socket) {
        return std::unexpected{std::move(socket.error())};
    }
    const Endpoint local{.address = bind_address(scope), .port = port};
    if (auto status = detail::bind_exclusive(socket->get(), local); !status) {
        return std::unexpected{std::move(status.error())};
    }
    if (::listen(socket->get(), k_listen_backlog) == SOCKET_ERROR) {
        return std::unexpected{detail::last_socket_error("listen")};
    }
    auto bound = detail::bound_port(socket->get());
    if (!bound) {
        return std::unexpected{std::move(bound.error())};
    }
    return TcpListener{std::move(*socket), *bound};
}

Result<std::optional<TcpConnection>> TcpListener::accept(std::chrono::milliseconds timeout) const {
    auto events = detail::poll_one(m_socket.get(), POLLRDNORM, timeout);
    if (!events) {
        return std::unexpected{std::move(events.error())};
    }
    if (*events == 0) {
        return std::optional<TcpConnection>{};
    }

    sockaddr_in address{};
    int size = sizeof(address);
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): Winsock's sockaddr idiom.
    auto* generic = reinterpret_cast<sockaddr*>(&address);
    wil::unique_socket socket{::accept(m_socket.get(), generic, &size)};
    if (!socket) {
        return std::unexpected{detail::last_socket_error("accept")};
    }
    if (auto status = set_connection_options(socket.get()); !status) {
        return std::unexpected{std::move(status.error())};
    }
    return std::optional{TcpConnection{std::move(socket), detail::from_sockaddr(address)}};
}

} // namespace viewport::net

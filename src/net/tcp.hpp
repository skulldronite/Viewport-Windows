// TCP connections carrying length-prefixed frames (the control channel).
//
// Frame format: u32 little-endian payload length, then the payload. Receivers state the largest
// frame they accept, so a peer cannot make them allocate unbounded memory.
//
// All waits use WSAPoll with explicit timeouts rather than SO_RCVTIMEO, because Winsock leaves a
// connection in an undefined state after a socket-level receive timeout. A socket is never
// closed from another thread; shutdown() is the only call that may come from one. A local
// shutdown does not wake WSAPoll, so waits poll in short slices and check a cancellation flag
// between them (data still wakes the poll immediately, so this adds no latency).

#pragma once

// winsock2.h must precede wil/resource.h, which only defines unique_socket when it is present.
#include <winsock2.h>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include <wil/resource.h>

#include "common/error.hpp"
#include "net/endpoint.hpp"

namespace viewport::net {

/// Once a frame has started arriving, the rest must arrive within this time.
inline constexpr std::chrono::milliseconds k_frame_deadline{10'000};

class TcpConnection {
public:
    /// Connects with a timeout and enables TCP_NODELAY (no Nagle batching of small messages).
    [[nodiscard]] static Result<TcpConnection>
    connect(const Endpoint& endpoint, std::chrono::milliseconds timeout);

    /// True when data (or a close) is ready to read; false if `timeout` passed with nothing.
    [[nodiscard]] Result<bool> wait_readable(std::chrono::milliseconds timeout) const;

    /// Sends one frame. Blocks until the kernel has accepted all of it; fails if the peer takes
    /// nothing for several seconds.
    [[nodiscard]] Status send_frame(std::span<const std::byte> payload) const;

    /// Receives one frame of at most `max_size` bytes. ErrorKind::Closed if the peer closed the
    /// connection, ErrorKind::Protocol if the announced size is too large.
    [[nodiscard]] Result<std::vector<std::byte>> receive_frame(std::size_t max_size) const;

    /// Disables further sends and receives; a blocked wait or receive in another thread then
    /// fails with ErrorKind::Closed within k_poll_slice. The only member that may be called
    /// concurrently with others.
    void shutdown() const noexcept;

    /// Ends the connection so that everything already sent is delivered: stops sending, then
    /// drains incoming data until the peer closes or `timeout` passes. (Closing with unread
    /// data makes TCP send a reset, which can destroy the last message in transit.) Call from
    /// the thread that owns the connection.
    void close_gracefully(std::chrono::milliseconds timeout) const;

    [[nodiscard]] const Endpoint& peer() const noexcept { return m_peer; }

private:
    friend class TcpListener;

    TcpConnection(wil::unique_socket socket, const Endpoint& peer);

    [[nodiscard]] Status send_all(std::span<const std::byte> bytes) const;
    [[nodiscard]] Status
    receive_exact(std::span<std::byte> bytes, std::chrono::steady_clock::time_point deadline) const;

    wil::unique_socket m_socket;
    Endpoint m_peer;
    /// Heap-allocated so the connection stays movable; set by shutdown().
    std::unique_ptr<std::atomic<bool>> m_cancelled;
};

/// Longest a wait sleeps before re-checking for cancellation.
inline constexpr std::chrono::milliseconds k_poll_slice{100};

class TcpListener {
public:
    /// Listens on `port` (0 picks a free port, see port()).
    [[nodiscard]] static Result<TcpListener> listen(BindScope scope, std::uint16_t port);

    /// Waits up to `timeout` for a connection; std::nullopt if none arrived.
    [[nodiscard]] Result<std::optional<TcpConnection>>
    accept(std::chrono::milliseconds timeout) const;

    [[nodiscard]] std::uint16_t port() const noexcept { return m_port; }

private:
    TcpListener(wil::unique_socket socket, std::uint16_t port) noexcept;

    wil::unique_socket m_socket;
    std::uint16_t m_port = 0;
};

} // namespace viewport::net

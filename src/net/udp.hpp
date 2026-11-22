// UDP sockets for video and input datagrams.

#pragma once

// winsock2.h must precede wil/resource.h, which only defines unique_socket when it is present.
#include <winsock2.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

#include <wil/resource.h>

#include "common/error.hpp"
#include "net/endpoint.hpp"

namespace viewport::net {

class UdpSocket {
public:
    struct Received {
        Endpoint from;
        std::size_t size = 0; ///< Bytes written to the caller's buffer.
    };

    /// Binds `port` (0 picks a free port, see port()). Windows' "connection reset" reports for
    /// ICMP port-unreachable are disabled: otherwise one send to a closed port makes the next
    /// receive fail.
    [[nodiscard]] static Result<UdpSocket> bind(BindScope scope, std::uint16_t port);

    [[nodiscard]] Status
    send_to(const Endpoint& destination, std::span<const std::byte> datagram) const;

    /// Waits up to `timeout` for one datagram. std::nullopt on timeout, and for datagrams larger
    /// than `buffer` (those are truncated by the OS and therefore dropped).
    [[nodiscard]] Result<std::optional<Received>>
    receive_from(std::span<std::byte> buffer, std::chrono::milliseconds timeout) const;

    /// Enlarges the kernel buffers so bursts (a keyframe is ~100 packets) are not dropped.
    [[nodiscard]] Status set_buffer_sizes(int receive_bytes, int send_bytes) const;

    [[nodiscard]] std::uint16_t port() const noexcept { return m_port; }

private:
    UdpSocket(wil::unique_socket socket, std::uint16_t port) noexcept;

    wil::unique_socket m_socket;
    std::uint16_t m_port = 0;
};

} // namespace viewport::net

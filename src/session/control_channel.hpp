// The encrypted control channel of an established session: control messages, sealed with the
// session's stream keys, one per TCP frame.

#pragma once

#include <chrono>
#include <mutex>
#include <optional>
#include <span>
#include <vector>

#include "common/error.hpp"
#include "crypto/secure_channel.hpp"
#include "net/endpoint.hpp"
#include "net/tcp.hpp"
#include "protocol/control_messages.hpp"

namespace viewport::session {

class ControlChannel {
public:
    ControlChannel(net::TcpConnection connection, crypto::Key send_key, crypto::Key receive_key);

    /// Encrypts and sends one message. Safe to call from several threads.
    [[nodiscard]] Status send(const protocol::ControlMessage& message);

    /// Receives one message; std::nullopt if none arrived within `timeout`. Call from a single
    /// thread. Any error (including a forged or reordered message) ends the session.
    [[nodiscard]] Result<std::optional<protocol::ControlMessage>>
    receive(std::chrono::milliseconds timeout);

    /// The same as send() for a message encoded by the caller (the bulk connection).
    [[nodiscard]] Status send_bytes(std::span<const std::byte> plaintext);

    /// The same as receive() without decoding, for messages of up to max_size bytes.
    [[nodiscard]] Result<std::optional<std::vector<std::byte>>>
    receive_bytes(std::chrono::milliseconds timeout, std::size_t max_size);

    /// Unblocks receive() in another thread and closes the connection for both directions.
    void shutdown() const noexcept { m_connection.shutdown(); }

    /// Ends the session from the owning thread so the last message sent is delivered.
    void close() const { m_connection.close_gracefully(k_close_timeout); }

    static constexpr std::chrono::milliseconds k_close_timeout{500};

    [[nodiscard]] const net::Endpoint& peer() const noexcept { return m_connection.peer(); }

private:
    net::TcpConnection m_connection;
    std::mutex m_send_mutex; ///< Keeps the sealer's counter and the socket order in step.
    crypto::StreamSealer m_sealer;
    crypto::StreamOpener m_opener;
};

} // namespace viewport::session

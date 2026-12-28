#include "session/control_channel.hpp"

#include <chrono>
#include <cstddef>
#include <mutex>
#include <optional>
#include <utility>
#include <vector>

#include "common/error.hpp"
#include "crypto/secure_channel.hpp"
#include "net/tcp.hpp"
#include "protocol/constants.hpp"
#include "protocol/control_messages.hpp"

namespace viewport::session {

ControlChannel::ControlChannel(
    net::TcpConnection connection, crypto::Key send_key, crypto::Key receive_key
)
    : m_connection{std::move(connection)},
      m_sealer{std::move(send_key)},
      m_opener{std::move(receive_key)} {}

Status ControlChannel::send(const protocol::ControlMessage& message) {
    return send_bytes(protocol::encode_control_message(message));
}

Status ControlChannel::send_bytes(std::span<const std::byte> plaintext) {
    const std::scoped_lock lock{m_send_mutex};
    auto sealed = m_sealer.seal(plaintext);
    if (!sealed) {
        return std::unexpected{std::move(sealed.error())};
    }
    return m_connection.send_frame(*sealed);
}

Result<std::optional<std::vector<std::byte>>>
ControlChannel::receive_bytes(std::chrono::milliseconds timeout, std::size_t max_size) {
    auto readable = m_connection.wait_readable(timeout);
    if (!readable) {
        return std::unexpected{std::move(readable.error())};
    }
    if (!*readable) {
        return std::optional<std::vector<std::byte>>{};
    }
    auto frame = m_connection.receive_frame(max_size + crypto::k_tag_size);
    if (!frame) {
        return std::unexpected{std::move(frame.error())};
    }
    auto plaintext = m_opener.open(*frame);
    if (!plaintext) {
        return std::unexpected{std::move(plaintext.error())};
    }
    return std::optional{std::move(*plaintext)};
}

Result<std::optional<protocol::ControlMessage>>
ControlChannel::receive(std::chrono::milliseconds timeout) {
    auto plaintext = receive_bytes(timeout, protocol::k_max_control_message_size);
    if (!plaintext) {
        return std::unexpected{std::move(plaintext.error())};
    }
    if (!*plaintext) {
        return std::optional<protocol::ControlMessage>{};
    }
    auto message = protocol::decode_control_message(**plaintext);
    if (!message) {
        return std::unexpected{std::move(message.error())};
    }
    return std::optional{*message};
}
} // namespace viewport::session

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

namespace {

constexpr std::size_t k_max_sealed_message =
    protocol::k_max_control_message_size + crypto::k_tag_size;

} // namespace

ControlChannel::ControlChannel(
    net::TcpConnection connection, crypto::Key send_key, crypto::Key receive_key
)
    : m_connection{std::move(connection)},
      m_sealer{std::move(send_key)},
      m_opener{std::move(receive_key)} {}

Status ControlChannel::send(const protocol::ControlMessage& message) {
    const std::vector<std::byte> plaintext = protocol::encode_control_message(message);
    const std::scoped_lock lock{m_send_mutex};
    auto sealed = m_sealer.seal(plaintext);
    if (!sealed) {
        return std::unexpected{std::move(sealed.error())};
    }
    return m_connection.send_frame(*sealed);
}

Result<std::optional<protocol::ControlMessage>>
ControlChannel::receive(std::chrono::milliseconds timeout) {
    auto readable = m_connection.wait_readable(timeout);
    if (!readable) {
        return std::unexpected{std::move(readable.error())};
    }
    if (!*readable) {
        return std::optional<protocol::ControlMessage>{};
    }
    auto frame = m_connection.receive_frame(k_max_sealed_message);
    if (!frame) {
        return std::unexpected{std::move(frame.error())};
    }
    auto plaintext = m_opener.open(*frame);
    if (!plaintext) {
        return std::unexpected{std::move(plaintext.error())};
    }
    auto message = protocol::decode_control_message(*plaintext);
    if (!message) {
        return std::unexpected{std::move(message.error())};
    }
    return std::optional{*message};
}

} // namespace viewport::session

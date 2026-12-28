#include "session/handshake_io.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <format>
#include <memory>
#include <span>
#include <utility>
#include <vector>

#include "common/error.hpp"
#include "common/log.hpp"
#include "crypto/credential.hpp"
#include "crypto/handshake.hpp"
#include "crypto/handshake_messages.hpp"
#include "net/endpoint.hpp"
#include "net/tcp.hpp"
#include "session/control_channel.hpp"

namespace viewport::session {

namespace {

using Clock = std::chrono::steady_clock;

/// Every handshake message is far below this.
constexpr std::size_t k_max_handshake_frame = 128;

[[nodiscard]] Result<std::vector<std::byte>>
receive_before(const net::TcpConnection& connection, Clock::time_point deadline) {
    const auto wait =
        std::chrono::duration_cast<std::chrono::milliseconds>(deadline - Clock::now());
    auto readable = connection.wait_readable(std::max(wait, std::chrono::milliseconds{0}));
    if (!readable) {
        return std::unexpected{std::move(readable.error())};
    }
    if (!*readable) {
        return make_unexpected(ErrorKind::Timeout, "The handshake took too long.");
    }
    return connection.receive_frame(k_max_handshake_frame);
}

void send_reject(const net::TcpConnection& connection, crypto::RejectReason reason) {
    if (auto status = connection.send_frame(crypto::encode_reject(reason)); !status) {
        log::debug("could not send handshake rejection: {}", status.error().describe());
    }
}

/// Sends the Reject for `error`, then passes the error on.
[[nodiscard]] std::unexpected<Error>
reject_with(const net::TcpConnection& connection, Error error) {
    send_reject(connection, crypto::reject_reason_for(error));
    return std::unexpected{std::move(error)};
}

/// Picks the credential the client asked for, or refuses (the refusal is sent).
[[nodiscard]] Result<crypto::Credential> choose_credential(
    const net::TcpConnection& connection,
    std::span<const std::byte> client_hello,
    const CredentialSource& choose
) {
    auto hello = crypto::read_client_hello(client_hello);
    if (!hello) {
        return reject_with(connection, std::move(hello.error()));
    }
    auto chosen = choose(hello->credential);
    if (!chosen) {
        send_reject(connection, chosen.error());
        return make_unexpected(
            ErrorKind::Refused, std::format("refused (reason {})", static_cast<int>(chosen.error()))
        );
    }
    return std::move(*chosen);
}

} // namespace

Result<EstablishedSession> connect_to_host(
    const net::Endpoint& host,
    crypto::Credential credential,
    std::chrono::milliseconds connect_timeout
) {
    auto connection = net::TcpConnection::connect(host, connect_timeout);
    if (!connection) {
        return std::unexpected{std::move(connection.error())};
    }
    const auto deadline = Clock::now() + k_handshake_timeout;

    const crypto::CredentialKind kind = credential.kind();
    auto handshake = crypto::ClientHandshake::start(std::move(credential));
    if (!handshake) {
        return std::unexpected{std::move(handshake.error())};
    }
    if (auto sent = connection->send_frame(handshake->hello()); !sent) {
        return std::unexpected{std::move(sent.error())};
    }

    auto host_hello = receive_before(*connection, deadline);
    if (!host_hello) {
        return std::unexpected{std::move(host_hello.error())};
    }
    auto proof = handshake->on_host_hello(*host_hello);
    if (!proof) {
        return std::unexpected{std::move(proof.error())};
    }
    if (auto sent = connection->send_frame(*proof); !sent) {
        return std::unexpected{std::move(sent.error())};
    }

    auto host_proof = receive_before(*connection, deadline);
    if (!host_proof) {
        return std::unexpected{std::move(host_proof.error())};
    }
    auto keys = handshake->on_host_proof(*host_proof);
    if (!keys) {
        return std::unexpected{std::move(keys.error())};
    }

    return EstablishedSession{
        .control = std::make_unique<ControlChannel>(
            std::move(*connection),
            std::move(keys->client_to_host_control),
            std::move(keys->host_to_client_control)
        ),
        .send_datagram_key = std::move(keys->client_to_host_datagram),
        .receive_datagram_key = std::move(keys->host_to_client_datagram),
        .resume_key = std::move(keys->resume),
        .bulk_key = std::move(keys->bulk),
        .credential = kind,
    };
}

Result<EstablishedSession>
accept_client(net::TcpConnection connection, const CredentialSource& choose) {
    const auto deadline = Clock::now() + k_handshake_timeout;

    auto client_hello = receive_before(connection, deadline);
    if (!client_hello) {
        return std::unexpected{std::move(client_hello.error())};
    }
    auto credential = choose_credential(connection, *client_hello, choose);
    if (!credential) {
        return std::unexpected{std::move(credential.error())};
    }
    auto handshake = crypto::HostHandshake::accept(*credential, *client_hello);
    if (!handshake) {
        return reject_with(connection, std::move(handshake.error()));
    }
    if (auto sent = connection.send_frame(handshake->hello()); !sent) {
        return std::unexpected{std::move(sent.error())};
    }

    auto client_proof = receive_before(connection, deadline);
    if (!client_proof) {
        return std::unexpected{std::move(client_proof.error())};
    }
    auto completion = handshake->on_client_proof(*client_proof);
    if (!completion) {
        return reject_with(connection, std::move(completion.error()));
    }
    if (auto sent = connection.send_frame(completion->proof); !sent) {
        return std::unexpected{std::move(sent.error())};
    }

    auto& keys = completion->keys;
    return EstablishedSession{
        .control = std::make_unique<ControlChannel>(
            std::move(connection),
            std::move(keys.host_to_client_control),
            std::move(keys.client_to_host_control)
        ),
        .send_datagram_key = std::move(keys.host_to_client_datagram),
        .receive_datagram_key = std::move(keys.client_to_host_datagram),
        .resume_key = std::move(keys.resume),
        .bulk_key = std::move(keys.bulk),
        .credential = credential->kind(),
    };
}

} // namespace viewport::session

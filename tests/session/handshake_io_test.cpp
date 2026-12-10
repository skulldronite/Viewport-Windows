#include "session/handshake_io.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <cstddef>
#include <future>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "crypto/credential.hpp"
#include "crypto/handshake_messages.hpp"
#include "crypto/pin.hpp"
#include "crypto/secure_channel.hpp"
#include "net/endpoint.hpp"
#include "net/tcp.hpp"
#include "net/winsock.hpp"
#include "protocol/control_messages.hpp"

namespace viewport::session {
namespace {

using namespace std::chrono_literals;

[[nodiscard]] crypto::Credential pin_of(std::string_view digits) {
    return crypto::Credential::from_pin(crypto::Pin::parse(digits).value());
}

/// A host that only accepts the PIN `digits` (and refuses any attempt to resume).
[[nodiscard]] CredentialSource pin_source(std::string_view digits) {
    return [pin = std::string{digits}](crypto::CredentialKind kind) -> CredentialChoice {
        if (kind != crypto::CredentialKind::Pin) {
            return std::unexpected{crypto::RejectReason::ResumeUnavailable};
        }
        return pin_of(pin);
    };
}

class HandshakeIoTest : public ::testing::Test {
protected:
    void SetUp() override {
        m_winsock.emplace(net::WinsockSession::start().value());
        m_listener.emplace(net::TcpListener::listen(net::BindScope::LoopbackOnly, 0).value());
    }

    [[nodiscard]] net::Endpoint host_endpoint() const {
        return net::Endpoint{.address = net::Ipv4Address::loopback(), .port = m_listener->port()};
    }

    /// Accepts one connection on a background thread and runs `host_side` on it.
    template <typename Function>
    [[nodiscard]] auto serve(Function host_side) {
        using Outcome = decltype(host_side(std::declval<net::TcpConnection>()));
        auto work = [this, host_side] mutable {
            auto accepted = m_listener->accept(5s).value();
            return host_side(std::move(accepted.value()));
        };
        std::packaged_task<Outcome()> task{std::move(work)};
        auto future = task.get_future();
        m_server = std::jthread{std::move(task)};
        return future;
    }

    std::optional<net::WinsockSession> m_winsock;
    std::optional<net::TcpListener> m_listener;
    std::jthread m_server;
};

TEST_F(HandshakeIoTest, CorrectPinEstablishesAnEncryptedSession) {
    auto host_future = serve([](net::TcpConnection connection) {
        return accept_client(std::move(connection), pin_source("482915"));
    });
    auto client = connect_to_host(host_endpoint(), pin_of("482915"), 2s);
    auto host = host_future.get();
    ASSERT_TRUE(client.has_value()) << client.error().describe();
    ASSERT_TRUE(host.has_value()) << host.error().describe();

    const protocol::ControlMessage ping = protocol::Ping{.sequence = 9, .sent_at_us = 123};
    ASSERT_TRUE(client->control->send(ping).has_value());
    const auto at_host = host->control->receive(2s);
    ASSERT_TRUE(at_host.has_value() && at_host->has_value());
    EXPECT_EQ(**at_host, ping);

    const protocol::ControlMessage reply = protocol::Disconnect{};
    ASSERT_TRUE(host->control->send(reply).has_value());
    const auto at_client = client->control->receive(2s);
    ASSERT_TRUE(at_client.has_value() && at_client->has_value());
    EXPECT_EQ(**at_client, reply);
}

TEST_F(HandshakeIoTest, DatagramKeysInteroperate) {
    auto host_future = serve([](net::TcpConnection connection) {
        return accept_client(std::move(connection), pin_source("111222"));
    });
    auto client = connect_to_host(host_endpoint(), pin_of("111222"), 2s).value();
    auto host = host_future.get().value();

    crypto::DatagramSealer client_sealer{std::move(client.send_datagram_key)};
    crypto::DatagramOpener host_opener{std::move(host.receive_datagram_key)};
    const std::vector payload{std::byte{7}, std::byte{8}};
    const auto opened = host_opener.open(client_sealer.seal(2, payload).value());
    ASSERT_TRUE(opened.has_value());
    EXPECT_EQ(opened->payload, payload);

    crypto::DatagramSealer host_sealer{std::move(host.send_datagram_key)};
    crypto::DatagramOpener client_opener{std::move(client.receive_datagram_key)};
    EXPECT_TRUE(client_opener.open(host_sealer.seal(1, payload).value()).has_value());
}

TEST_F(HandshakeIoTest, WrongPinFailsOnBothSides) {
    auto host_future = serve([](net::TcpConnection connection) {
        return accept_client(std::move(connection), pin_source("000001"));
    });
    const auto client = connect_to_host(host_endpoint(), pin_of("000002"), 2s);
    const auto host = host_future.get();
    ASSERT_FALSE(client.has_value());
    ASSERT_FALSE(host.has_value());
    EXPECT_EQ(client.error().kind(), ErrorKind::Authentication);
    EXPECT_EQ(host.error().kind(), ErrorKind::Authentication);
}

TEST_F(HandshakeIoTest, SilentClientTimesOutInsteadOfHanging) {
    auto host_future = serve([](net::TcpConnection connection) {
        return accept_client(std::move(connection), pin_source("123123"));
    });
    // Connect but never send a hello; the host gives up after k_handshake_timeout.
    const auto silent = net::TcpConnection::connect(host_endpoint(), 2s);
    ASSERT_TRUE(silent.has_value());
    const auto host = host_future.get();
    ASSERT_FALSE(host.has_value());
    EXPECT_EQ(host.error().kind(), ErrorKind::Timeout);
}

TEST_F(HandshakeIoTest, ReceiveReturnsNothingWhenIdle) {
    auto host_future = serve([](net::TcpConnection connection) {
        return accept_client(std::move(connection), pin_source("777777"));
    });
    const auto client = connect_to_host(host_endpoint(), pin_of("777777"), 2s).value();
    const auto host = host_future.get().value();
    const auto nothing = host.control->receive(30ms);
    ASSERT_TRUE(nothing.has_value());
    EXPECT_FALSE(nothing->has_value());
}

TEST_F(HandshakeIoTest, ResumeKeyFromASessionOpensTheNext) {
    auto first_host = serve([](net::TcpConnection connection) {
        return accept_client(std::move(connection), pin_source("246802"));
    });
    const auto first = connect_to_host(host_endpoint(), pin_of("246802"), 2s).value();
    auto first_at_host = first_host.get().value();
    EXPECT_EQ(first.credential, crypto::CredentialKind::Pin);

    auto resumed_host = serve([&first_at_host](net::TcpConnection connection) {
        return accept_client(
            std::move(connection),
            [&first_at_host](crypto::CredentialKind kind) -> CredentialChoice {
                if (kind != crypto::CredentialKind::Resume) {
                    return std::unexpected{crypto::RejectReason::Busy};
                }
                return crypto::Credential::from_resume_key(first_at_host.resume_key);
            }
        );
    });
    auto resumed =
        connect_to_host(host_endpoint(), crypto::Credential::from_resume_key(first.resume_key), 2s);
    auto resumed_at_host = resumed_host.get();
    ASSERT_TRUE(resumed.has_value()) << resumed.error().describe();
    ASSERT_TRUE(resumed_at_host.has_value()) << resumed_at_host.error().describe();
    EXPECT_EQ(resumed->credential, crypto::CredentialKind::Resume);
    EXPECT_EQ(resumed_at_host->credential, crypto::CredentialKind::Resume);
}

TEST_F(HandshakeIoTest, RefusalReachesTheClient) {
    auto host_future = serve([](net::TcpConnection connection) {
        return accept_client(std::move(connection), pin_source("123456"));
    });
    const crypto::Key stale{};
    const auto client =
        connect_to_host(host_endpoint(), crypto::Credential::from_resume_key(stale), 2s);
    const auto host = host_future.get();
    ASSERT_FALSE(client.has_value());
    ASSERT_FALSE(host.has_value());
    EXPECT_EQ(client.error().kind(), ErrorKind::Refused);
    EXPECT_EQ(host.error().kind(), ErrorKind::Refused);
}

} // namespace
} // namespace viewport::session

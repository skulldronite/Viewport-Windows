#include "net/tcp.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <cstddef>
#include <optional>
#include <thread>
#include <utility>
#include <vector>

#include "net/endpoint.hpp"
#include "net/winsock.hpp"

namespace viewport::net {
namespace {

using namespace std::chrono_literals;

class TcpTest : public ::testing::Test {
protected:
    void SetUp() override {
        auto winsock = WinsockSession::start();
        ASSERT_TRUE(winsock.has_value());
        m_winsock.emplace(std::move(*winsock));
        auto listener = TcpListener::listen(BindScope::LoopbackOnly, 0);
        ASSERT_TRUE(listener.has_value()) << listener.error().describe();
        m_listener.emplace(std::move(*listener));
    }

    [[nodiscard]] Endpoint listener_endpoint() const {
        return Endpoint{.address = Ipv4Address::loopback(), .port = m_listener->port()};
    }

    /// Connects a client and accepts it, returning {client, server}.
    [[nodiscard]] std::pair<TcpConnection, TcpConnection> connected_pair() const {
        auto client = TcpConnection::connect(listener_endpoint(), 2s);
        EXPECT_TRUE(client.has_value());
        auto server = m_listener->accept(2s);
        EXPECT_TRUE(server.has_value() && server->has_value());
        return {std::move(*client), std::move(**server)};
    }

    std::optional<WinsockSession> m_winsock;
    std::optional<TcpListener> m_listener;
};

[[nodiscard]] std::vector<std::byte> payload(std::size_t size) {
    std::vector<std::byte> bytes(size);
    for (std::size_t index = 0; index < size; ++index) {
        bytes.at(index) = static_cast<std::byte>(index % 251U);
    }
    return bytes;
}

TEST_F(TcpTest, ListenerPicksAFreePort) {
    EXPECT_NE(m_listener->port(), 0);
}

TEST_F(TcpTest, AcceptTimesOutWithoutAConnection) {
    const auto accepted = m_listener->accept(50ms);
    ASSERT_TRUE(accepted.has_value());
    EXPECT_FALSE(accepted->has_value());
}

TEST_F(TcpTest, FramesTravelBothWays) {
    auto [client, server] = connected_pair();
    EXPECT_EQ(server.peer().address, Ipv4Address::loopback());

    ASSERT_TRUE(client.send_frame(payload(10)).has_value());
    ASSERT_TRUE(client.send_frame(payload(70'000)).has_value());
    ASSERT_TRUE(client.send_frame({}).has_value());
    EXPECT_EQ(server.receive_frame(100'000), payload(10));
    EXPECT_EQ(server.receive_frame(100'000), payload(70'000));
    EXPECT_EQ(server.receive_frame(100'000), std::vector<std::byte>{});

    ASSERT_TRUE(server.send_frame(payload(5)).has_value());
    EXPECT_EQ(client.receive_frame(16), payload(5));
}

TEST_F(TcpTest, OversizedFramesAreRefused) {
    auto [client, server] = connected_pair();
    ASSERT_TRUE(client.send_frame(payload(1000)).has_value());
    const auto frame = server.receive_frame(999);
    ASSERT_FALSE(frame.has_value());
    EXPECT_EQ(frame.error().kind(), ErrorKind::Protocol);
}

TEST_F(TcpTest, WaitReadableReflectsPendingData) {
    auto [client, server] = connected_pair();
    EXPECT_EQ(server.wait_readable(20ms), false);
    ASSERT_TRUE(client.send_frame(payload(3)).has_value());
    EXPECT_EQ(server.wait_readable(2s), true);
}

TEST_F(TcpTest, PeerCloseIsReportedAsClosed) {
    auto pair = connected_pair();
    {
        const TcpConnection closing = std::move(pair.first);
    }
    const auto frame = pair.second.receive_frame(100);
    ASSERT_FALSE(frame.has_value());
    EXPECT_EQ(frame.error().kind(), ErrorKind::Closed);
}

TEST_F(TcpTest, ShutdownUnblocksAWaitInAnotherThread) {
    auto [client, server] = connected_pair();
    const std::jthread closer{[&server] {
        std::this_thread::sleep_for(50ms);
        server.shutdown();
    }};
    const auto start = std::chrono::steady_clock::now();
    const auto frame = server.receive_frame(100);
    ASSERT_FALSE(frame.has_value());
    EXPECT_EQ(frame.error().kind(), ErrorKind::Closed);
    EXPECT_LT(std::chrono::steady_clock::now() - start, 1s); // 50 ms + at most one poll slice
}

TEST_F(TcpTest, SendingToAPeerThatStopsReadingGivesUp) {
    auto [client, server] = connected_pair();
    const auto block = payload(std::size_t{1} << 20U);
    const auto start = std::chrono::steady_clock::now();
    Status sent;
    for (int count = 0; count < 256 && sent; ++count) {
        sent = client.send_frame(block);
    }
    EXPECT_FALSE(sent.has_value());
    EXPECT_LT(std::chrono::steady_clock::now() - start, 15s);
}

TEST_F(TcpTest, ConnectingToAClosedPortFails) {
    const std::uint16_t port = m_listener->port();
    m_listener.reset();
    const auto connection =
        TcpConnection::connect(Endpoint{.address = Ipv4Address::loopback(), .port = port}, 2s);
    EXPECT_FALSE(connection.has_value());
}

TEST_F(TcpTest, ConnectingToAnUnreachableAddressTimesOut) {
    // 192.0.2.0/24 is TEST-NET-1: never routed, so the connect either times out or fails fast.
    const auto start = std::chrono::steady_clock::now();
    const Endpoint unreachable{.address = Ipv4Address{.octets = {192, 0, 2, 1}}, .port = 45710};
    EXPECT_FALSE(TcpConnection::connect(unreachable, 300ms).has_value());
    EXPECT_LT(std::chrono::steady_clock::now() - start, 5s);
}

} // namespace
} // namespace viewport::net

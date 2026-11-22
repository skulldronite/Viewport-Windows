#include "net/udp.hpp"

#include <gtest/gtest.h>

#include <array>
#include <chrono>
#include <cstddef>
#include <optional>
#include <utility>
#include <vector>

#include "net/endpoint.hpp"
#include "net/winsock.hpp"

namespace viewport::net {
namespace {

using namespace std::chrono_literals;

class UdpTest : public ::testing::Test {
protected:
    void SetUp() override {
        auto winsock = WinsockSession::start();
        ASSERT_TRUE(winsock.has_value());
        m_winsock.emplace(std::move(*winsock));
        auto a = UdpSocket::bind(BindScope::LoopbackOnly, 0);
        auto b = UdpSocket::bind(BindScope::LoopbackOnly, 0);
        ASSERT_TRUE(a.has_value() && b.has_value());
        m_a.emplace(std::move(*a));
        m_b.emplace(std::move(*b));
    }

    [[nodiscard]] static Endpoint endpoint_of(const UdpSocket& socket) {
        return Endpoint{.address = Ipv4Address::loopback(), .port = socket.port()};
    }

    std::optional<WinsockSession> m_winsock;
    std::optional<UdpSocket> m_a;
    std::optional<UdpSocket> m_b;
};

TEST_F(UdpTest, DatagramArrivesWithItsSender) {
    const std::vector<std::byte> datagram(1200, std::byte{0x5A});
    ASSERT_TRUE(m_a->send_to(endpoint_of(*m_b), datagram).has_value());

    std::array<std::byte, 1400> buffer{};
    const auto received = m_b->receive_from(buffer, 2s);
    ASSERT_TRUE(received.has_value() && received->has_value());
    EXPECT_EQ((*received)->size, datagram.size());
    EXPECT_EQ((*received)->from, endpoint_of(*m_a));
    EXPECT_TRUE(std::equal(datagram.begin(), datagram.end(), buffer.begin()));
}

TEST_F(UdpTest, ReceiveTimesOutQuietly) {
    std::array<std::byte, 64> buffer{};
    const auto received = m_b->receive_from(buffer, 20ms);
    ASSERT_TRUE(received.has_value());
    EXPECT_FALSE(received->has_value());
}

TEST_F(UdpTest, OversizedDatagramIsDroppedAndTheSocketKeepsWorking) {
    ASSERT_TRUE(m_a->send_to(endpoint_of(*m_b), std::vector<std::byte>(2000)).has_value());
    ASSERT_TRUE(m_a->send_to(endpoint_of(*m_b), std::vector<std::byte>(10)).has_value());

    std::array<std::byte, 1400> buffer{};
    const auto dropped = m_b->receive_from(buffer, 2s);
    ASSERT_TRUE(dropped.has_value());
    EXPECT_FALSE(dropped->has_value());
    const auto next = m_b->receive_from(buffer, 2s);
    ASSERT_TRUE(next.has_value() && next->has_value());
    EXPECT_EQ((*next)->size, 10U);
}

TEST_F(UdpTest, SendingToAClosedPortDoesNotBreakLaterReceives) {
    const Endpoint closed = endpoint_of(*m_b);
    m_b.reset();
    ASSERT_TRUE(m_a->send_to(closed, std::vector<std::byte>(8)).has_value());

    auto c = UdpSocket::bind(BindScope::LoopbackOnly, 0);
    ASSERT_TRUE(c.has_value());
    ASSERT_TRUE(c->send_to(endpoint_of(*m_a), std::vector<std::byte>(4)).has_value());
    std::array<std::byte, 64> buffer{};
    std::optional<UdpSocket::Received> received;
    for (int attempt = 0; attempt < 3 && !received; ++attempt) {
        auto result = m_a->receive_from(buffer, 1s);
        ASSERT_TRUE(result.has_value()) << result.error().describe();
        received = *result;
    }
    ASSERT_TRUE(received.has_value());
    EXPECT_EQ(received->size, 4U);
}

TEST_F(UdpTest, BufferSizesCanBeRaised) {
    EXPECT_TRUE(m_a->set_buffer_sizes(4 * 1024 * 1024, 1024 * 1024).has_value());
}

TEST_F(UdpTest, PortCannotBeBoundTwice) {
    EXPECT_FALSE(UdpSocket::bind(BindScope::LoopbackOnly, m_a->port()).has_value());
}

} // namespace
} // namespace viewport::net

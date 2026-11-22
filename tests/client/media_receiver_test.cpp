// Loopback test of the client's UDP side against a fake host (no GPU needed).

#include "client/video/media_receiver.hpp"

#include <gtest/gtest.h>

#include <array>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <mutex>
#include <optional>
#include <vector>

#include "crypto/secure_channel.hpp"
#include "crypto/sodium.hpp"
#include "net/endpoint.hpp"
#include "net/udp.hpp"
#include "net/winsock.hpp"
#include "protocol/constants.hpp"
#include "protocol/datagram.hpp"
#include "protocol/video_framing.hpp"

namespace viewport::client {
namespace {

using namespace std::chrono_literals;

constexpr auto k_hello = static_cast<std::uint8_t>(protocol::DatagramType::Hello);
constexpr auto k_video = static_cast<std::uint8_t>(protocol::DatagramType::Video);

[[nodiscard]] std::array<std::byte, crypto::k_key_size> key_bytes() {
    std::array<std::byte, crypto::k_key_size> bytes{};
    crypto::random_bytes(bytes);
    return bytes;
}

/// Frames handed over by the receiver thread.
class FrameBox {
public:
    void put(protocol::AssembledFrame frame) {
        {
            const std::scoped_lock lock{m_mutex};
            m_frame = std::move(frame);
        }
        m_changed.notify_all();
    }

    [[nodiscard]] std::optional<protocol::AssembledFrame> wait(std::chrono::milliseconds timeout) {
        std::unique_lock lock{m_mutex};
        m_changed.wait_for(lock, timeout, [this] { return m_frame.has_value(); });
        return m_frame;
    }

private:
    std::mutex m_mutex;
    std::condition_variable m_changed;
    std::optional<protocol::AssembledFrame> m_frame;
};

TEST(MediaReceiverTest, RegistersWithHelloAndReassemblesAuthenticVideo) {
    const auto winsock = net::WinsockSession::start();
    ASSERT_TRUE(winsock.has_value());
    ASSERT_TRUE(crypto::initialise().has_value());

    auto host = net::UdpSocket::bind(net::BindScope::LoopbackOnly, 0);
    ASSERT_TRUE(host.has_value());
    const net::Endpoint host_endpoint{
        .address = net::Ipv4Address::loopback(),
        .port = host->port(),
    };
    const auto client_to_host = key_bytes();
    const auto host_to_client = key_bytes();

    FrameBox box;
    auto receiver = MediaReceiver::start(
        host_endpoint,
        crypto::Key{client_to_host},
        crypto::Key{host_to_client},
        [&box](protocol::AssembledFrame frame) { box.put(std::move(frame)); }
    );
    ASSERT_TRUE(receiver.has_value()) << receiver.error().describe();

    // The fake host gets an authentic Hello and learns where the client is.
    std::array<std::byte, protocol::k_max_datagram_size> buffer{};
    const auto hello = host->receive_from(buffer, 2s);
    ASSERT_TRUE(hello.has_value() && hello->has_value());
    crypto::DatagramOpener host_opener{crypto::Key{client_to_host}};
    const auto opened = host_opener.open(std::span{buffer}.first((*hello)->size));
    ASSERT_TRUE(opened.has_value());
    EXPECT_EQ(opened->type, k_hello);
    const net::Endpoint client = (*hello)->from;

    // A correctly encrypted packet from a different socket is refused.
    crypto::DatagramSealer sealer{crypto::Key{host_to_client}};
    auto impostor = net::UdpSocket::bind(net::BindScope::LoopbackOnly, 0);
    ASSERT_TRUE(impostor.has_value());
    std::vector<std::byte> frame(5000, std::byte{0x5A});
    const protocol::FrameInfo info{
        .frame_number = 1,
        .capture_time_us = 1,
        .encode_duration_us = 1,
        .keyframe = true,
    };
    for (const auto& packet : protocol::packetize_frame(info, frame)) {
        ASSERT_TRUE(impostor->send_to(client, sealer.seal(k_video, packet).value()).has_value());
    }
    EXPECT_FALSE(box.wait(300ms).has_value());

    // The same frame from the real host arrives.
    const protocol::FrameInfo real{
        .frame_number = 2,
        .capture_time_us = 1,
        .encode_duration_us = 1,
        .keyframe = true,
    };
    for (const auto& packet : protocol::packetize_frame(real, frame)) {
        ASSERT_TRUE(host->send_to(client, sealer.seal(k_video, packet).value()).has_value());
    }
    const auto delivered = box.wait(2s);
    ASSERT_TRUE(delivered.has_value());
    EXPECT_EQ(delivered->info.frame_number, 2U);
    EXPECT_EQ(delivered->data, frame);
    EXPECT_GT((*receiver)->datagrams_rejected(), 0U);
}

} // namespace
} // namespace viewport::client

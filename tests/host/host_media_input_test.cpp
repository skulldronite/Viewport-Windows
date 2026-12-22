// The host's input path over real UDP on loopback: authenticated input datagrams reach the
// engine exactly once and are acknowledged; anything else is ignored. No GPU needed.

#include "host/broker/host_media.hpp"

#include <gtest/gtest.h>

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <vector>

#include "crypto/secure_channel.hpp"
#include "crypto/sodium.hpp"
#include "host/engine/host_engine.hpp"
#include "net/endpoint.hpp"
#include "net/udp.hpp"
#include "net/winsock.hpp"
#include "protocol/constants.hpp"
#include "protocol/datagram.hpp"
#include "protocol/input_events.hpp"
#include "protocol/input_packet.hpp"

namespace viewport::host {
namespace {

using namespace std::chrono_literals;

constexpr auto k_input = static_cast<std::uint8_t>(protocol::DatagramType::Input);
constexpr auto k_input_ack = static_cast<std::uint8_t>(protocol::DatagramType::InputAck);

[[nodiscard]] std::array<std::byte, crypto::k_key_size> random_key_bytes() {
    std::array<std::byte, crypto::k_key_size> bytes{};
    crypto::random_bytes(bytes);
    return bytes;
}

/// Records the input it is given and counts the releases; produces nothing.
class RecordingEngine final : public HostEngine {
public:
    void connect_outputs(EngineOutputs /*outputs*/) override {}
    Result<protocol::StreamStarted>
    start_video(const protocol::StreamRequest& /*request*/, SourceSize /*source*/) override {
        return make_unexpected(ErrorKind::Unsupported, "no video in this test");
    }
    void stop_video() override {}
    void request_keyframe() noexcept override {}
    Status start_audio() override { return {}; }
    void stop_audio() override {}
    void apply_input(std::span<const protocol::InputEvent> events) override {
        const std::scoped_lock lock{m_mutex};
        m_applied.insert(m_applied.end(), events.begin(), events.end());
    }
    void release_input() override {
        const std::scoped_lock lock{m_mutex};
        ++m_releases;
    }

    [[nodiscard]] std::vector<protocol::InputEvent> applied() {
        const std::scoped_lock lock{m_mutex};
        return m_applied;
    }
    [[nodiscard]] int releases() {
        const std::scoped_lock lock{m_mutex};
        return m_releases;
    }

private:
    std::mutex m_mutex;
    std::vector<protocol::InputEvent> m_applied;
    int m_releases = 0;
};

class HostMediaInputTest : public ::testing::Test {
protected:
    void SetUp() override {
        ASSERT_TRUE(m_winsock.has_value());
        ASSERT_TRUE(crypto::initialise().has_value());
        auto media = HostMedia::start(net::BindScope::LoopbackOnly, 0, m_engine);
        ASSERT_TRUE(media.has_value()) << media.error().describe();
        m_media = std::move(*media);
        m_media->begin_session(
            net::Ipv4Address::loopback(),
            crypto::Key{m_host_to_client},
            crypto::Key{m_client_to_host}
        );
        auto client = net::UdpSocket::bind(net::BindScope::LoopbackOnly, 0);
        ASSERT_TRUE(client.has_value());
        m_client.emplace(std::move(*client));
    }

    void send(crypto::DatagramSealer& sealer, const protocol::InputPacket& packet) {
        const auto sealed = sealer.seal(k_input, protocol::encode_input_packet(packet));
        ASSERT_TRUE(sealed.has_value());
        const net::Endpoint host{.address = net::Ipv4Address::loopback(), .port = m_media->port()};
        ASSERT_TRUE(m_client->send_to(host, *sealed).has_value());
    }

    /// The next acknowledgement from the host, if one arrives in time.
    [[nodiscard]] std::optional<protocol::InputAck> receive_ack(std::chrono::milliseconds timeout) {
        std::array<std::byte, protocol::k_max_datagram_size> buffer{};
        auto received = m_client->receive_from(buffer, timeout);
        if (!received || !received->has_value()) {
            return std::nullopt;
        }
        const auto opened = m_opener.open(std::span{buffer}.first((*received)->size));
        if (!opened || opened->type != k_input_ack) {
            return std::nullopt;
        }
        return protocol::decode_input_ack(opened->payload);
    }

    Result<net::WinsockSession> m_winsock = net::WinsockSession::start();
    std::array<std::byte, crypto::k_key_size> m_host_to_client = random_key_bytes();
    std::array<std::byte, crypto::k_key_size> m_client_to_host = random_key_bytes();
    crypto::DatagramSealer m_sealer{crypto::Key{m_client_to_host}};
    crypto::DatagramOpener m_opener{crypto::Key{m_host_to_client}};
    RecordingEngine m_engine; ///< Before m_media, which uses it until destroyed.
    std::unique_ptr<HostMedia> m_media;
    std::optional<net::UdpSocket> m_client;
};

/// A move and a click (a function: a static vector's initialisation could throw).
[[nodiscard]] protocol::InputPacket sample_packet() {
    return protocol::InputPacket{
        .first_sequence = 0,
        .events = {
            protocol::MouseMove{.x = 10, .y = 20},
            protocol::MouseButtonEvent{.button = protocol::MouseButton::Left, .pressed = true},
        },
    };
}

TEST_F(HostMediaInputTest, AppliesAndAcknowledgesInput) {
    send(m_sealer, sample_packet());
    const auto ack = receive_ack(2s);
    ASSERT_TRUE(ack.has_value());
    EXPECT_EQ(ack->next_sequence, 2U);
    EXPECT_EQ(m_engine.applied(), sample_packet().events);
}

TEST_F(HostMediaInputTest, DuplicatesAreAcknowledgedButNotReapplied) {
    send(m_sealer, sample_packet());
    ASSERT_TRUE(receive_ack(2s).has_value());
    send(m_sealer, sample_packet()); // the client never saw the first ack
    const auto ack = receive_ack(2s);
    ASSERT_TRUE(ack.has_value());
    EXPECT_EQ(ack->next_sequence, 2U);
    EXPECT_EQ(m_engine.applied().size(), 2U);
}

TEST_F(HostMediaInputTest, IgnoresInputSealedWithAnotherKey) {
    crypto::DatagramSealer forger{crypto::Key{random_key_bytes()}};
    send(forger, sample_packet());
    EXPECT_FALSE(receive_ack(300ms).has_value());
    EXPECT_TRUE(m_engine.applied().empty());
}

TEST_F(HostMediaInputTest, NothingIsAppliedAfterTheSessionEnds) {
    const int before = m_engine.releases();
    m_media->end_session();
    EXPECT_EQ(m_engine.releases(), before + 1); // held keys are lifted
    send(m_sealer, sample_packet());
    EXPECT_FALSE(receive_ack(300ms).has_value());
    EXPECT_TRUE(m_engine.applied().empty());
}

} // namespace
} // namespace viewport::host

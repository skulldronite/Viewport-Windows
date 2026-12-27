// End-to-end test of the host's video path over real UDP on loopback: a fake client registers
// with an encrypted Hello, then receives, decrypts and reassembles live desktop frames.
// Skips itself if the primary monitor's chip cannot encode HEVC.

#include "host/broker/host_media.hpp"

#include <gtest/gtest.h>

#include <array>
#include <chrono>
#include <cstddef>
#include <optional>
#include <vector>

#include "crypto/secure_channel.hpp"
#include "crypto/sodium.hpp"
#include "host/broker/stream_config.hpp"
#include "host/engine/local_engine.hpp"
#include "host/video/encoder_choice.hpp"
#include "host/video/gpu_device.hpp"
#include "net/endpoint.hpp"
#include "net/udp.hpp"
#include "net/winsock.hpp"
#include "protocol/constants.hpp"
#include "protocol/datagram.hpp"
#include "protocol/video_framing.hpp"

namespace viewport::host {
namespace {

using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

constexpr auto k_hello = static_cast<std::uint8_t>(protocol::DatagramType::Hello);
constexpr auto k_video = static_cast<std::uint8_t>(protocol::DatagramType::Video);

[[nodiscard]] std::array<std::byte, crypto::k_key_size> random_key_bytes() {
    std::array<std::byte, crypto::k_key_size> bytes{};
    crypto::random_bytes(bytes);
    return bytes;
}

/// Receives until a complete frame is reassembled or `timeout` passes.
[[nodiscard]] std::optional<protocol::AssembledFrame> receive_frame(
    const net::UdpSocket& socket, crypto::DatagramOpener& opener, std::chrono::milliseconds timeout
) {
    protocol::FrameReassembler reassembler;
    std::array<std::byte, protocol::k_max_datagram_size> buffer{};
    const auto deadline = Clock::now() + timeout;
    while (Clock::now() < deadline) {
        auto received = socket.receive_from(buffer, 100ms);
        if (!received || !received->has_value()) {
            continue;
        }
        const auto opened = opener.open(std::span{buffer}.first((*received)->size));
        if (!opened || opened->type != k_video) {
            continue;
        }
        if (auto frame = reassembler.add(opened->payload)) {
            return frame;
        }
    }
    return std::nullopt;
}

TEST(HostMediaTest, StreamsEncryptedVideoOnlyToTheAuthenticatedClient) {
    const auto gpu = create_device_for_primary_output();
    if (!gpu || !probe_encoder(*gpu).support.hevc) {
        GTEST_SKIP() << "the primary chip has no HEVC encoder";
    }
    const auto winsock = net::WinsockSession::start();
    ASSERT_TRUE(winsock.has_value());
    ASSERT_TRUE(crypto::initialise().has_value());

    LocalEngine engine;
    auto media = HostMedia::start(net::BindScope::LoopbackOnly, 0, engine);
    ASSERT_TRUE(media.has_value()) << media.error().describe();
    const auto host_to_client = random_key_bytes();
    const auto client_to_host = random_key_bytes();
    (*media)->begin_session(
        net::Ipv4Address::loopback(), crypto::Key{host_to_client}, crypto::Key{client_to_host}
    );
    const protocol::StreamRequest request{
        .preference = protocol::CodecPreference::Hevc,
        .decodes_h264 = true,
        .decodes_hevc = true,
        .width = 1280,
        .height = 720,
        .frame_rate = 60,
        .bitrate_kbps = 10'000,
    };
    constexpr SourceSize k_desktop{.width = 2560, .height = 1440};
    const auto started = (*media)->start_video(request, k_desktop);
    ASSERT_TRUE(started.has_value()) << started.error().describe();
    EXPECT_EQ(started->bitrate_kbps, 10'000U);

    const auto client = net::UdpSocket::bind(net::BindScope::LoopbackOnly, 0);
    ASSERT_TRUE(client.has_value());
    const net::Endpoint host{.address = net::Ipv4Address::loopback(), .port = (*media)->port()};
    crypto::DatagramOpener opener{crypto::Key{host_to_client}};

    // A Hello sealed with the wrong key must not attract any video.
    crypto::DatagramSealer forger{crypto::Key{random_key_bytes()}};
    ASSERT_TRUE(client->send_to(host, forger.seal(k_hello, {}).value()).has_value());
    EXPECT_FALSE(receive_frame(*client, opener, 500ms).has_value());

    // The genuine Hello registers the client and a keyframe follows promptly. A predicted frame
    // already in flight at that moment may arrive first; clients wait for the keyframe.
    crypto::DatagramSealer hello{crypto::Key{client_to_host}};
    ASSERT_TRUE(client->send_to(host, hello.seal(k_hello, {}).value()).has_value());
    std::optional<protocol::AssembledFrame> keyframe;
    for (int frames = 0; frames < 10 && !keyframe; ++frames) {
        auto frame = receive_frame(*client, opener, 3s);
        ASSERT_TRUE(frame.has_value());
        if (frame->info.keyframe) {
            keyframe = std::move(frame);
        }
    }
    ASSERT_TRUE(keyframe.has_value());
    ASSERT_GT(keyframe->data.size(), 5U);
    // Annex B start code, then an HEVC VPS NAL header (type 32 -> first byte 0x40). Some
    // encoders (AMD's) put an access unit delimiter (type 35, two header bytes and one of
    // payload) in front.
    const bool delimited = keyframe->data.at(4) == std::byte{0x46};
    EXPECT_EQ(keyframe->data.at(delimited ? 11 : 4), std::byte{0x40});

    (*media)->end_session();
}

} // namespace
} // namespace viewport::host

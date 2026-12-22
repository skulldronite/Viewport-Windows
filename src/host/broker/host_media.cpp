#include "host/broker/host_media.hpp"

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <stop_token>
#include <thread>
#include <utility>
#include <vector>

#include "common/error.hpp"
#include "common/log.hpp"
#include "crypto/secure_channel.hpp"
#include "net/endpoint.hpp"
#include "net/tcp.hpp"
#include "net/udp.hpp"
#include "protocol/constants.hpp"
#include "protocol/datagram.hpp"
#include "protocol/input_events.hpp"
#include "protocol/input_packet.hpp"
#include "protocol/input_sequencing.hpp"
#include "protocol/video_framing.hpp"

namespace viewport::host {

namespace {

/// Large enough for a keyframe burst (hundreds of datagrams) without blocking the sender.
constexpr int k_send_buffer_bytes = 4 * 1024 * 1024;
constexpr int k_receive_buffer_bytes = 1024 * 1024;

constexpr auto k_video = static_cast<std::uint8_t>(protocol::DatagramType::Video);
constexpr auto k_hello = static_cast<std::uint8_t>(protocol::DatagramType::Hello);
constexpr auto k_input = static_cast<std::uint8_t>(protocol::DatagramType::Input);
constexpr auto k_input_ack = static_cast<std::uint8_t>(protocol::DatagramType::InputAck);
constexpr auto k_audio = static_cast<std::uint8_t>(protocol::DatagramType::Audio);

} // namespace

HostMedia::HostMedia(net::UdpSocket socket, HostEngine& engine)
    : m_socket{std::move(socket)}, m_engine{engine} {}

Result<std::unique_ptr<HostMedia>> HostMedia::start(
    net::BindScope scope, std::uint16_t port, HostEngine& engine, PointerHandler pointer
) {
    auto socket = net::UdpSocket::bind(scope, port);
    if (!socket) {
        return std::unexpected{std::move(socket.error())};
    }
    if (auto sized = socket->set_buffer_sizes(k_receive_buffer_bytes, k_send_buffer_bytes);
        !sized) {
        log::warning("could not enlarge UDP buffers: {}", sized.error().describe());
    }
    // Private constructor, so std::make_unique cannot be used.
    std::unique_ptr<HostMedia> media{new HostMedia{std::move(*socket), engine}};
    auto* const raw = media.get();
    engine.connect_outputs(
        EngineOutputs{
            .frame = [raw](const auto& info, auto encoded) { raw->send_frame(info, encoded); },
            .audio = [raw](auto payload) { raw->send_audio(payload); },
            .pointer = std::move(pointer),
        }
    );
    media->m_receiver =
        std::jthread{[raw](const std::stop_token& stop) { raw->receive_loop(stop); }};
    return media;
}

HostMedia::~HostMedia() {
    m_engine.stop_video();
    m_engine.stop_audio();
    m_receiver.request_stop();
    if (m_receiver.joinable()) {
        m_receiver.join();
    }
    m_engine.release_input();
}

void HostMedia::begin_session(
    const net::Ipv4Address& client, crypto::Key send_key, crypto::Key receive_key
) {
    end_session();
    {
        const std::scoped_lock lock{m_send_mutex};
        m_sealer.emplace(std::move(send_key));
        m_endpoint.reset();
    }
    {
        const std::scoped_lock lock{m_input_mutex};
        m_inbox.emplace();
    }
    const std::scoped_lock lock{m_receive_mutex};
    m_client = client;
    m_opener.emplace(std::move(receive_key));
}

Result<protocol::StreamStarted>
HostMedia::start_video(const protocol::StreamRequest& request, SourceSize source) {
    return m_engine.start_video(request, source);
}

void HostMedia::request_keyframe() noexcept {
    m_engine.request_keyframe();
}

Status HostMedia::start_audio() {
    return m_engine.start_audio();
}

void HostMedia::stop_audio() {
    m_engine.stop_audio();
}

void HostMedia::end_session() {
    m_engine.stop_video();
    m_engine.stop_audio();
    {
        const std::scoped_lock lock{m_receive_mutex};
        m_client.reset();
        m_opener.reset();
    }
    {
        const std::scoped_lock lock{m_input_mutex};
        m_inbox.reset();
    }
    m_engine.release_input(); // after the inbox is gone, so nothing can be pressed again
    const std::scoped_lock lock{m_send_mutex};
    m_sealer.reset();
    m_endpoint.reset();
}

void HostMedia::receive_loop(const std::stop_token& stop) {
    std::array<std::byte, protocol::k_max_datagram_size> buffer{};
    while (!stop.stop_requested()) {
        auto received = m_socket.receive_from(buffer, net::k_poll_slice);
        if (!received) {
            log::warning("UDP receive failed: {}", received.error().describe());
            std::this_thread::sleep_for(net::k_poll_slice);
            continue;
        }
        if (received->has_value()) {
            handle_datagram((*received)->from, std::span{buffer}.first((*received)->size));
        }
    }
}

void HostMedia::handle_datagram(const net::Endpoint& from, std::span<const std::byte> datagram) {
    std::optional<crypto::Datagram> opened;
    {
        const std::scoped_lock lock{m_receive_mutex};
        if (!m_client || !m_opener || from.address != *m_client) {
            return; // not from the authenticated client
        }
        opened = m_opener->open(datagram);
    }
    if (!opened) {
        return; // forged or replayed
    }
    if (opened->type == k_hello) {
        register_endpoint(from);
    } else if (opened->type == k_input) {
        handle_input(from, opened->payload);
    }
}

void HostMedia::register_endpoint(const net::Endpoint& from) {
    bool newly_registered = false;
    {
        const std::scoped_lock lock{m_send_mutex};
        if (m_sealer && m_endpoint != from) {
            newly_registered = !m_endpoint.has_value();
            m_endpoint = from;
        }
    }
    if (newly_registered) {
        log::info("client media endpoint {}", net::to_string(from));
        request_keyframe(); // so the first picture does not wait for a desktop change
    }
}

void HostMedia::handle_input(const net::Endpoint& from, std::span<const std::byte> payload) {
    const auto packet = protocol::decode_input_packet(payload);
    if (!packet) {
        log::debug("malformed input datagram ignored");
        return;
    }
    protocol::InputAck ack{};
    {
        const std::scoped_lock lock{m_input_mutex};
        if (!m_inbox) {
            return; // the session ended while this datagram was being opened
        }
        const auto fresh = m_inbox->accept(*packet);
        ack = m_inbox->acknowledgement();
        if (!fresh.empty()) {
            m_engine.apply_input(fresh);
        }
    }

    // Acknowledge every input datagram, even a duplicate: the previous ack may have been lost.
    const auto encoded = protocol::encode_input_ack(ack);
    const std::scoped_lock lock{m_send_mutex};
    if (!m_sealer) {
        return;
    }
    auto sealed = m_sealer->seal(k_input_ack, encoded);
    if (!sealed) {
        log::error("could not seal an input acknowledgement: {}", sealed.error().describe());
        return;
    }
    if (auto sent = m_socket.send_to(from, *sealed); !sent) {
        log::debug("input acknowledgement not sent: {}", sent.error().describe());
    }
}

void HostMedia::send_frame(const protocol::FrameInfo& info, std::span<const std::byte> encoded) {
    const auto packets = protocol::packetize_frame(info, encoded);
    const std::scoped_lock lock{m_send_mutex};
    if (!m_sealer || !m_endpoint) {
        return; // the client has not told us where it is yet
    }
    for (const auto& packet : packets) {
        auto sealed = m_sealer->seal(k_video, packet);
        if (!sealed) {
            log::error("could not seal a video packet: {}", sealed.error().describe());
            return;
        }
        if (auto sent = m_socket.send_to(*m_endpoint, *sealed); !sent) {
            log::debug("video packet not sent: {}", sent.error().describe());
            return;
        }
    }
}

void HostMedia::send_audio(std::span<const std::byte> payload) {
    const std::scoped_lock lock{m_send_mutex};
    if (!m_sealer || !m_endpoint) {
        return;
    }
    auto sealed = m_sealer->seal(k_audio, payload);
    if (!sealed) {
        log::error("could not seal an audio packet: {}", sealed.error().describe());
        return;
    }
    if (auto sent = m_socket.send_to(*m_endpoint, *sealed); !sent) {
        log::debug("audio packet not sent: {}", sent.error().describe());
    }
}

} // namespace viewport::host

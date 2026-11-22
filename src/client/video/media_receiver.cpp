#include "client/video/media_receiver.hpp"

#include <windows.h>

#include <algorithm>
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

#include "client/video/diagnostics.hpp"
#include "client/video/stream_statistics.hpp"
#include "common/clock.hpp"
#include "common/error.hpp"
#include "common/log.hpp"
#include "common/mmcss.hpp"
#include "crypto/secure_channel.hpp"
#include "net/endpoint.hpp"
#include "net/tcp.hpp"
#include "net/udp.hpp"
#include "protocol/constants.hpp"
#include "protocol/datagram.hpp"
#include "protocol/input_events.hpp"
#include "protocol/input_packet.hpp"
#include "protocol/video_framing.hpp"

namespace viewport::client {

namespace {

using Clock = std::chrono::steady_clock;

/// Room for a keyframe burst (hundreds of datagrams) while the receiver thread is busy.
constexpr int k_receive_buffer_bytes = 8 * 1024 * 1024;
constexpr int k_send_buffer_bytes = 64 * 1024;

constexpr auto k_hello = static_cast<std::uint8_t>(protocol::DatagramType::Hello);
constexpr auto k_video = static_cast<std::uint8_t>(protocol::DatagramType::Video);
constexpr auto k_input = static_cast<std::uint8_t>(protocol::DatagramType::Input);
constexpr auto k_input_ack = static_cast<std::uint8_t>(protocol::DatagramType::InputAck);

} // namespace

MediaReceiver::MediaReceiver(
    net::UdpSocket socket,
    const net::Endpoint& host,
    crypto::Key send_key,
    crypto::Key receive_key,
    FrameHandler on_frame,
    StreamStatistics* statistics,
    Diagnostics* diagnostics
)
    : m_socket{std::move(socket)},
      m_host{host},
      m_sealer{std::move(send_key)},
      m_opener{std::move(receive_key)},
      m_on_frame{std::move(on_frame)},
      m_statistics{statistics},
      m_diagnostics{diagnostics} {}

Result<std::unique_ptr<MediaReceiver>> MediaReceiver::start(
    const net::Endpoint& host,
    crypto::Key send_key,
    crypto::Key receive_key,
    FrameHandler on_frame,
    StreamStatistics* statistics,
    Diagnostics* diagnostics
) {
    // Loopback hosts are reached through the loopback interface; everything else through LAN.
    const auto scope =
        host.address.is_loopback() ? net::BindScope::LoopbackOnly : net::BindScope::AnyInterface;
    auto socket = net::UdpSocket::bind(scope, 0);
    if (!socket) {
        return std::unexpected{std::move(socket.error())};
    }
    if (auto sized = socket->set_buffer_sizes(k_receive_buffer_bytes, k_send_buffer_bytes);
        !sized) {
        log::warning("could not enlarge UDP buffers: {}", sized.error().describe());
    }
    // Private constructor, so std::make_unique cannot be used.
    std::unique_ptr<MediaReceiver> receiver{new MediaReceiver{
        std::move(*socket),
        host,
        std::move(send_key),
        std::move(receive_key),
        std::move(on_frame),
        statistics,
        diagnostics,
    }};
    receiver->m_thread =
        std::jthread{[raw = receiver.get()](const std::stop_token& stop) { raw->run(stop); }};
    return receiver;
}

MediaReceiver::~MediaReceiver() {
    m_thread.request_stop();
    if (m_thread.joinable()) {
        m_thread.join();
    }
}

void MediaReceiver::send_hello() {
    const std::scoped_lock lock{m_send_mutex};
    auto sealed = m_sealer.seal(k_hello, {});
    if (!sealed) {
        log::error("could not seal Hello: {}", sealed.error().describe());
        return;
    }
    if (auto sent = m_socket.send_to(m_host, *sealed); !sent) {
        log::debug("Hello not sent: {}", sent.error().describe());
    }
}

void MediaReceiver::send_input(std::span<const protocol::InputEvent> events) {
    const std::scoped_lock lock{m_send_mutex};
    const bool was_empty = m_outbox.empty();
    for (const auto& event : events) {
        if (!m_outbox.push(event)) {
            log::warning("input dropped: the host has not acknowledged input for a while");
        }
    }
    if (was_empty && !m_outbox.empty()) {
        m_unacknowledged_since = monotonic_microseconds();
    }
    if (m_diagnostics != nullptr) {
        m_diagnostics->on_input_sent(events.size());
    }
    send_pending_input();
}

void MediaReceiver::handle_input_ack(std::span<const std::byte> payload) {
    const auto ack = protocol::decode_input_ack(payload);
    if (!ack) {
        m_rejected.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    const std::scoped_lock lock{m_send_mutex};
    if (!m_outbox.acknowledge(*ack)) {
        return;
    }
    const std::uint64_t now = monotonic_microseconds();
    if (m_diagnostics != nullptr && m_unacknowledged_since) {
        m_diagnostics->on_input_acknowledged(now - *m_unacknowledged_since);
    }
    // Events still waiting were sent no earlier than the acknowledged ones: measure from now.
    m_unacknowledged_since = m_outbox.empty() ? std::nullopt : std::optional{now};
}

std::chrono::milliseconds MediaReceiver::resend_input_if_due() {
    const std::scoped_lock lock{m_send_mutex};
    if (m_outbox.empty()) {
        return net::k_poll_slice;
    }
    const auto waited = Clock::now() - m_last_input_send;
    if (waited >= k_input_resend_interval) {
        if (m_diagnostics != nullptr) {
            m_diagnostics->on_input_resent();
        }
        send_pending_input();
        return k_input_resend_interval;
    }
    return std::chrono::ceil<std::chrono::milliseconds>(k_input_resend_interval - waited);
}

void MediaReceiver::send_pending_input() {
    const auto packet = m_outbox.packet();
    if (!packet) {
        return;
    }
    auto sealed = m_sealer.seal(k_input, protocol::encode_input_packet(*packet));
    if (!sealed) {
        log::error("could not seal input: {}", sealed.error().describe());
        return;
    }
    if (auto sent = m_socket.send_to(m_host, *sealed); !sent) {
        log::debug("input not sent: {}", sent.error().describe());
    }
    m_last_input_send = Clock::now();
}

void MediaReceiver::run(const std::stop_token& stop) {
    // Time-critical media work: MMCSS "Playback" profile.
    const MmcssScope priority{L"Playback"};

    std::array<std::byte, protocol::k_max_datagram_size> buffer{};
    auto next_hello = Clock::now();
    while (!stop.stop_requested()) {
        if (Clock::now() >= next_hello) {
            send_hello();
            next_hello = Clock::now() + k_hello_interval;
        }
        const auto wait = std::min(resend_input_if_due(), net::k_poll_slice);
        auto received = m_socket.receive_from(buffer, wait);
        if (!received) {
            log::warning("UDP receive failed: {}", received.error().describe());
            std::this_thread::sleep_for(net::k_poll_slice);
            continue;
        }
        if (!received->has_value()) {
            continue;
        }
        if ((*received)->from != m_host) {
            m_rejected.fetch_add(1, std::memory_order_relaxed);
            continue;
        }
        const auto opened = m_opener.open(std::span{buffer}.first((*received)->size));
        if (opened && opened->type == k_input_ack) {
            handle_input_ack(opened->payload);
            continue;
        }
        if (!opened || opened->type != k_video) {
            m_rejected.fetch_add(1, std::memory_order_relaxed);
            continue;
        }
        m_datagrams.fetch_add(1, std::memory_order_relaxed);
        handle_video(opened->payload);
    }
}

void MediaReceiver::handle_video(std::span<const std::byte> payload) {
    const std::uint64_t now = monotonic_microseconds();
    auto frame = m_reassembler.add(payload, now);
    if (frame && m_diagnostics != nullptr && now >= frame->first_packet_us) {
        m_diagnostics->on_frame_assembled(now - frame->first_packet_us);
    }
    if (m_statistics != nullptr) {
        const std::uint64_t lost = m_reassembler.lost_packets();
        const std::uint64_t ignored = m_reassembler.ignored_packets();
        m_statistics->on_video_packet(lost - m_lost_recorded, ignored - m_ignored_recorded);
        m_lost_recorded = lost;
        m_ignored_recorded = ignored;
        if (frame) {
            m_statistics->on_frame_complete(*frame, now);
        }
    }
    if (frame) {
        m_on_frame(std::move(*frame));
    }
}

} // namespace viewport::client

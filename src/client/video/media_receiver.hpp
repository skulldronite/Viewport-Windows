// The client's UDP side.
//
// Tells the host where to send video with an encrypted Hello, repeated every second as a
// keepalive (it also keeps the firewall's reply path open, so the laptop needs no firewall rule).
// Receives video datagrams, drops anything that fails authentication or replays, reassembles
// frames and hands each complete one to a callback on the receiver thread.

#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <stop_token>
#include <thread>

#include "common/error.hpp"
#include "crypto/secure_channel.hpp"
#include "net/endpoint.hpp"
#include "net/udp.hpp"
#include "protocol/video_framing.hpp"

namespace viewport::client {

/// Called on the receiver thread for every complete frame; keep it fast (latency path).
using FrameHandler = std::function<void(protocol::AssembledFrame)>;

class MediaReceiver {
public:
    static constexpr std::chrono::seconds k_hello_interval{1};

    [[nodiscard]] static Result<std::unique_ptr<MediaReceiver>> start(
        const net::Endpoint& host,
        crypto::Key send_key,
        crypto::Key receive_key,
        FrameHandler on_frame
    );

    MediaReceiver(const MediaReceiver&) = delete;
    MediaReceiver& operator=(const MediaReceiver&) = delete;
    MediaReceiver(MediaReceiver&&) = delete;
    MediaReceiver& operator=(MediaReceiver&&) = delete;
    ~MediaReceiver();

    [[nodiscard]] std::uint64_t datagrams_received() const noexcept {
        return m_datagrams.load(std::memory_order_relaxed);
    }
    [[nodiscard]] std::uint64_t datagrams_rejected() const noexcept {
        return m_rejected.load(std::memory_order_relaxed);
    }

private:
    MediaReceiver(
        net::UdpSocket socket,
        const net::Endpoint& host,
        crypto::Key send_key,
        crypto::Key receive_key,
        FrameHandler on_frame
    );

    void run(const std::stop_token& stop);
    void send_hello();

    net::UdpSocket m_socket;
    net::Endpoint m_host;
    crypto::DatagramSealer m_sealer;
    crypto::DatagramOpener m_opener;
    FrameHandler m_on_frame;
    protocol::FrameReassembler m_reassembler;
    std::atomic<std::uint64_t> m_datagrams{0};
    std::atomic<std::uint64_t> m_rejected{0};
    std::jthread m_thread; ///< Last member: joined before the others are destroyed.
};

} // namespace viewport::client

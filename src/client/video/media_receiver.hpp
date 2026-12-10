// The client's UDP side.
//
// Tells the host where to send video with an encrypted Hello, repeated every second as a
// keepalive (it also keeps the firewall's reply path open, so the laptop needs no firewall rule).
// Receives video datagrams, drops anything that fails authentication or replays, reassembles
// frames and hands each complete one to a callback on the receiver thread.
//
// Sends input the same way: an InputOutbox keeps every event until the host acknowledges it,
// and each input datagram repeats all of them. Input goes out the moment it happens; if events
// stay unacknowledged (a datagram or its ack was lost) they are resent every 20 ms.
//
// Audio datagrams (the PC's sound) go to their own handler, also on the receiver thread.
//
// Packets and complete frames are recorded in an optional StreamStatistics.

#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <stop_token>
#include <thread>

#include "client/video/stream_statistics.hpp"
#include "common/error.hpp"
#include "crypto/secure_channel.hpp"
#include "net/endpoint.hpp"
#include "net/udp.hpp"
#include "protocol/audio_packet.hpp"
#include "protocol/input_events.hpp"
#include "protocol/input_sequencing.hpp"
#include "protocol/video_framing.hpp"

namespace viewport::client {

/// Called on the receiver thread for every complete frame; keep it fast (latency path).
using FrameHandler = std::function<void(protocol::AssembledFrame)>;
/// Called on the receiver thread for every audio packet; its frames borrow the datagram.
using AudioHandler = std::function<void(const protocol::AudioPacket&)>;

class MediaReceiver {
public:
    static constexpr std::chrono::seconds k_hello_interval{1};
    static constexpr std::chrono::milliseconds k_input_resend_interval{20};

    [[nodiscard]] static Result<std::unique_ptr<MediaReceiver>> start(
        const net::Endpoint& host,
        crypto::Key send_key,
        crypto::Key receive_key,
        FrameHandler on_frame,
        StreamStatistics* statistics = nullptr, ///< If set, must outlive the receiver.
        AudioHandler on_audio = {}
    );

    MediaReceiver(const MediaReceiver&) = delete;
    MediaReceiver& operator=(const MediaReceiver&) = delete;
    MediaReceiver(MediaReceiver&&) = delete;
    MediaReceiver& operator=(MediaReceiver&&) = delete;
    ~MediaReceiver();

    /// Sends input events to the host, reliably and in order. Safe from any thread.
    void send_input(std::span<const protocol::InputEvent> events);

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
        FrameHandler on_frame,
        StreamStatistics* statistics,
        AudioHandler on_audio
    );

    void run(const std::stop_token& stop);
    void handle_video(std::span<const std::byte> payload);
    void handle_audio(std::span<const std::byte> payload);
    void send_hello();
    void handle_input_ack(std::span<const std::byte> payload);
    /// Resends unacknowledged input if it has waited long enough; returns how long the receiver
    /// may sleep before the next check.
    [[nodiscard]] std::chrono::milliseconds resend_input_if_due();
    void send_pending_input(); ///< Requires m_send_mutex.

    net::UdpSocket m_socket;
    net::Endpoint m_host;

    std::mutex m_send_mutex; ///< Guards the sealer and the input state (UI and receiver threads).
    crypto::DatagramSealer m_sealer;
    protocol::InputOutbox m_outbox;
    std::chrono::steady_clock::time_point m_last_input_send;

    crypto::DatagramOpener m_opener;
    FrameHandler m_on_frame;
    AudioHandler m_on_audio;
    protocol::FrameReassembler m_reassembler;
    StreamStatistics* m_statistics;
    std::uint64_t m_lost_recorded = 0; ///< Reassembler totals already passed to m_statistics.
    std::uint64_t m_ignored_recorded = 0;
    std::atomic<std::uint64_t> m_datagrams{0};
    std::atomic<std::uint64_t> m_rejected{0};
    std::jthread m_thread; ///< Last member: joined before the others are destroyed.
};

} // namespace viewport::client

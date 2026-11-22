// The host's UDP side: one socket on the Viewport port for the whole run.
//
// During a session it learns where to send video only from the client's authenticated Hello
// datagrams, and only from the address that completed the PIN handshake; anything else fails
// decryption and is ignored, so nobody can redirect the stream. When the client's endpoint first
// registers, a keyframe is requested so the picture appears at once.
//
// Sending (streamer thread) and receiving (receiver thread) use separate locks, so a keyframe
// burst never delays incoming datagrams.

#pragma once

#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <stop_token>
#include <thread>

#include "common/error.hpp"
#include "crypto/secure_channel.hpp"
#include "host/video/video_streamer.hpp"
#include "net/endpoint.hpp"
#include "net/udp.hpp"
#include "protocol/control_messages.hpp"
#include "protocol/video_framing.hpp"

namespace viewport::host {

class HostMedia {
public:
    [[nodiscard]] static Result<std::unique_ptr<HostMedia>>
    start(net::BindScope scope, std::uint16_t port);

    HostMedia(const HostMedia&) = delete;
    HostMedia& operator=(const HostMedia&) = delete;
    HostMedia(HostMedia&&) = delete;
    HostMedia& operator=(HostMedia&&) = delete;
    ~HostMedia();

    /// A client authenticated from `client`: accept its datagrams (opened with `receive_key`)
    /// and seal ours with `send_key`. Replaces any previous session.
    void
    begin_session(const net::Ipv4Address& client, crypto::Key send_key, crypto::Key receive_key);

    /// Starts, or restarts with new settings, the video stream of the current session.
    [[nodiscard]] Status start_video(const protocol::StreamStarted& stream);

    void request_keyframe() noexcept;

    /// Stops video and forgets the session's keys and endpoint.
    void end_session();

    [[nodiscard]] std::uint16_t port() const noexcept { return m_socket.port(); }

private:
    explicit HostMedia(net::UdpSocket socket);

    void receive_loop(const std::stop_token& stop);
    void handle_datagram(const net::Endpoint& from, std::span<const std::byte> datagram);
    void send_frame(const protocol::FrameInfo& info, std::span<const std::byte> encoded);
    void stop_video();

    net::UdpSocket m_socket;

    std::mutex m_receive_mutex; ///< Guards the fields below (receiver thread side).
    std::optional<net::Ipv4Address> m_client;
    std::optional<crypto::DatagramOpener> m_opener;

    std::mutex m_send_mutex; ///< Guards the fields below (streamer thread side).
    std::optional<crypto::DatagramSealer> m_sealer;
    std::optional<net::Endpoint> m_endpoint;

    std::mutex m_streamer_mutex; ///< Guards m_streamer itself (not its work).
    std::unique_ptr<VideoStreamer> m_streamer;

    std::jthread m_receiver; ///< Last member: joined before the others are destroyed.
};

} // namespace viewport::host

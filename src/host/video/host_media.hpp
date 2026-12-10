// The host's UDP side: one socket on the Viewport port for the whole run.
//
// During a session it learns where to send video only from the client's authenticated Hello
// datagrams, and only from the address that completed the PIN handshake; anything else fails
// decryption and is ignored, so nobody can redirect the stream. When the client's endpoint first
// registers, a keyframe is requested so the picture appears at once.
//
// Input datagrams from the client are sequenced by an InputInbox (each event applied once, in
// order), handed to the input handler on the receiver thread, and acknowledged at once.
//
// The PC's sound goes out the same way when the client asks for it (AudioStreamer).
//
// Sending (streamer and audio threads) and receiving (receiver thread) use separate locks, so a
// keyframe burst never delays incoming datagrams.

#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <stop_token>
#include <thread>

#include "common/error.hpp"
#include "crypto/secure_channel.hpp"
#include "host/audio/audio_streamer.hpp"
#include "host/video/video_streamer.hpp"
#include "net/endpoint.hpp"
#include "net/udp.hpp"
#include "protocol/control_messages.hpp"
#include "protocol/input_events.hpp"
#include "protocol/input_sequencing.hpp"
#include "protocol/video_framing.hpp"

namespace viewport::host {

class HostMedia {
public:
    struct Handlers {
        /// Each client input event once, in order, on the receiver thread.
        std::function<void(std::span<const protocol::InputEvent>)> input;
        /// Mouse pointer changes while video runs, on the streamer thread.
        PointerSink pointer;
    };

    [[nodiscard]] static Result<std::unique_ptr<HostMedia>>
    start(net::BindScope scope, std::uint16_t port, Handlers handlers);

    HostMedia(const HostMedia&) = delete;
    HostMedia& operator=(const HostMedia&) = delete;
    HostMedia(HostMedia&&) = delete;
    HostMedia& operator=(HostMedia&&) = delete;
    ~HostMedia();

    /// A client authenticated from `client`: accept its datagrams (opened with `receive_key`)
    /// and seal ours with `send_key`. Replaces any previous session.
    void
    begin_session(const net::Ipv4Address& client, crypto::Key send_key, crypto::Key receive_key);

    /// Starts, or restarts with new settings, the video stream of the current session: what
    /// `request` asks for, from a desktop of `source` size. Returns the stream as configured.
    [[nodiscard]] Result<protocol::StreamStarted>
    start_video(const protocol::StreamRequest& request, SourceSize source);

    void request_keyframe() noexcept;

    /// Starts sending the PC's sound in the current session, unless it already is.
    [[nodiscard]] Status start_audio();
    void stop_audio();

    /// Stops video and sound and forgets the session's keys and endpoint. On return the input
    /// handler is not running and will not be called for this session again.
    void end_session();

    [[nodiscard]] std::uint16_t port() const noexcept { return m_socket.port(); }

private:
    HostMedia(net::UdpSocket socket, Handlers handlers);

    void receive_loop(const std::stop_token& stop);
    void handle_datagram(const net::Endpoint& from, std::span<const std::byte> datagram);
    void register_endpoint(const net::Endpoint& from);
    void handle_input(const net::Endpoint& from, std::span<const std::byte> payload);
    void send_frame(const protocol::FrameInfo& info, std::span<const std::byte> encoded);
    void send_audio(std::span<const std::byte> payload);
    void stop_video();

    net::UdpSocket m_socket;
    Handlers m_handlers;

    std::mutex m_receive_mutex; ///< Guards the fields below (receiver thread side).
    std::optional<net::Ipv4Address> m_client;
    std::optional<crypto::DatagramOpener> m_opener;

    /// Guards m_inbox and is held while the input handler runs, so once end_session() returns
    /// no event of the old session can still be injected (it would undo a release_all()).
    std::mutex m_input_mutex;
    std::optional<protocol::InputInbox> m_inbox;

    std::mutex m_send_mutex; ///< Guards the fields below (streamer thread side).
    std::optional<crypto::DatagramSealer> m_sealer;
    std::optional<net::Endpoint> m_endpoint;

    std::mutex m_streamer_mutex; ///< Guards m_streamer itself (not its work).
    std::unique_ptr<VideoStreamer> m_streamer;

    std::mutex m_audio_mutex; ///< Guards m_audio itself (not its work).
    std::unique_ptr<AudioStreamer> m_audio;

    std::jthread m_receiver; ///< Last member: joined before the others are destroyed.
};

} // namespace viewport::host

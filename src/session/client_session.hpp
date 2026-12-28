// The client's side of an established session. Runs on its own thread: requests the stream,
// pings the host every second (which also measures round-trip time), and reports when the
// session ends for any reason.

#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <stop_token>
#include <string>
#include <thread>

#include "common/error.hpp"
#include "crypto/credential.hpp"
#include "crypto/secure_channel.hpp"
#include "net/endpoint.hpp"
#include "protocol/control_messages.hpp"
#include "session/control_channel.hpp"
#include "session/handshake_io.hpp"

namespace viewport::session {

inline constexpr std::chrono::seconds k_ping_interval{1};
/// The session ends if the host sends nothing (not even a pong) for this long.
inline constexpr std::chrono::seconds k_host_silence_limit{3};
inline constexpr std::chrono::seconds k_default_connect_timeout{3};

/// Called on the session thread: keep them short (e.g. post a window message). Never destroy
/// the ClientSession from inside one.
struct ClientSessionEvents {
    std::function<void(const protocol::StreamStarted&)> stream_started;
    /// The session ended. `resumable`: the connection was lost (not ended by either side), so
    /// take_resume_key() can bring the session back.
    std::function<void(const std::string& reason, bool resumable)> disconnected;
    /// The host's mouse pointer changed shape, or was hidden or shown.
    std::function<void(const protocol::CursorShape&)> cursor_shape;
    std::function<void(bool visible)> cursor_visibility;
    /// A piece of what was copied on the host's computer.
    std::function<void(const protocol::ClipboardChunk&)> clipboard_received;
};

class ClientSession {
public:
    struct DatagramKeys {
        crypto::Key send;
        crypto::Key receive;
    };

    /// Connects, authenticates with `credential` (the PIN, or the resume key of a lost session)
    /// and requests `request`. Blocks for up to the connect timeout plus the handshake timeout,
    /// so call it off the UI thread. Errors are worded for the user (wrong PIN, host busy, host
    /// not found, no longer waiting...).
    [[nodiscard]] static Result<std::unique_ptr<ClientSession>> connect(
        const net::Endpoint& host,
        crypto::Credential credential,
        const protocol::StreamRequest& request,
        ClientSessionEvents events,
        std::chrono::milliseconds connect_timeout = k_default_connect_timeout
    );

    ClientSession(const ClientSession&) = delete;
    ClientSession& operator=(const ClientSession&) = delete;
    ClientSession(ClientSession&&) = delete;
    ClientSession& operator=(ClientSession&&) = delete;

    /// Tells the host the user disconnected, then stops the thread.
    ~ClientSession();

    /// Sends a control message (e.g. SecureAttention). Safe from any thread.
    [[nodiscard]] Status send(const protocol::ControlMessage& message) const;

    /// Opens this session's bulk connection. Blocks like connect(); safe from any thread.
    [[nodiscard]] Result<std::unique_ptr<ControlChannel>> open_bulk() const;

    /// The latest measured round-trip time; zero until the first pong arrives.
    [[nodiscard]] std::chrono::microseconds round_trip_time() const noexcept;

    [[nodiscard]] const net::Endpoint& host() const noexcept { return m_host; }

    /// Hands the session's datagram keys to the media pipeline. Call once.
    [[nodiscard]] DatagramKeys take_datagram_keys() noexcept;

    /// The key that resumes this session after its connection is lost. Call once, after the
    /// disconnected event said the session can be resumed.
    [[nodiscard]] crypto::Key take_resume_key() noexcept;

private:
    struct Ending {
        std::string reason;
        bool resumable = false;
    };

    ClientSession(EstablishedSession session, ClientSessionEvents events);

    void run(const std::stop_token& stop);
    /// Why the session must end, or std::nullopt to continue.
    [[nodiscard]] std::optional<Ending> handle_message(const protocol::ControlMessage& message);

    EstablishedSession m_session;
    ClientSessionEvents m_events;
    net::Endpoint m_host;
    std::atomic<std::int64_t> m_round_trip_us{0};
    std::uint32_t m_ping_sequence = 0;
    std::jthread m_thread; ///< Last member: joined before the others are destroyed.
};

} // namespace viewport::session

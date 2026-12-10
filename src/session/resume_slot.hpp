// The host's memory of the one session that may come back after its connection drops.
//
// While a session runs, its resume key is "active": a client that noticed a drop before the host
// did may already present it, and then takes the session over. When the host sees the
// connection is lost, the key is kept "waiting" for the grace period; after that, or as soon as a
// session ends on purpose, it is forgotten. The key never leaves memory, and each session brings
// its own, so a key opens at most one further session. Times are passed in, so tests set them.

#pragma once

#include <chrono>
#include <cstdint>
#include <optional>

#include "crypto/credential.hpp"
#include "crypto/secure_channel.hpp"
#include "net/endpoint.hpp"

namespace viewport::session {

/// How long a host keeps a lost session for its client (the client plans its retries with it).
inline constexpr std::chrono::minutes k_default_resume_grace{30};

class ResumeSlot {
public:
    using Clock = std::chrono::steady_clock;

    explicit ResumeSlot(Clock::duration grace) noexcept : m_grace{grace} {}

    /// A session started; `key` can resume it.
    void activate(crypto::Key key, const net::Endpoint& client);

    /// The running session's connection was lost: keep its key until now + grace.
    void suspend(Clock::time_point now) noexcept;

    /// The session ended on purpose or was replaced: forget it.
    void clear() noexcept;

    /// The credential to answer a resume attempt with, if a session can still be resumed.
    [[nodiscard]] std::optional<crypto::Credential> resume_credential(Clock::time_point now) const;

    /// Forgets a waiting session whose grace period is over; true if that happened now.
    [[nodiscard]] bool expire(Clock::time_point now) noexcept;

    [[nodiscard]] bool active() const noexcept { return m_state == State::Active; }
    [[nodiscard]] bool waiting() const noexcept { return m_state == State::Waiting; }
    /// The client of the session held (meaningful while active or waiting).
    [[nodiscard]] const net::Endpoint& client() const noexcept { return m_client; }
    [[nodiscard]] Clock::duration grace() const noexcept { return m_grace; }

private:
    enum class State : std::uint8_t {
        Empty,
        Active,
        Waiting,
    };

    Clock::duration m_grace;
    State m_state = State::Empty;
    crypto::Key m_key;
    net::Endpoint m_client{};
    Clock::time_point m_deadline;
};

} // namespace viewport::session

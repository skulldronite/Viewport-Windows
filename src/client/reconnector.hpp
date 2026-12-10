// When the client tries a lost session again, and when it gives up.
//
// Right after a drop the network often returns within seconds (a Wi-Fi hiccup), so attempts
// start at once and come about every second; after k_fast_period they slow to one every
// k_slow_interval, for as long as the host keeps the session (its grace period). Some answers end
// the attempts at once: the host is no longer waiting (Refused), does not accept the key
// (Authentication) or runs another version (Unsupported). Network failures, such as the host
// being unreachable or a timeout, only mean "not yet".

#pragma once

#include <chrono>

#include "common/error.hpp"

namespace viewport::client {

class Reconnector {
public:
    using Clock = std::chrono::steady_clock;

    static constexpr std::chrono::seconds k_fast_interval{1};
    static constexpr std::chrono::seconds k_fast_period{30};
    static constexpr std::chrono::seconds k_slow_interval{5};

    /// `grace`: how long the host keeps a lost session.
    Reconnector(Clock::time_point lost_at, Clock::duration grace) noexcept
        : m_lost_at{lost_at}, m_deadline{lost_at + grace}, m_next{lost_at} {}

    /// When the next attempt should start.
    [[nodiscard]] Clock::time_point next_attempt() const noexcept { return m_next; }

    /// When the host stops waiting; no attempt starts after it.
    [[nodiscard]] Clock::time_point deadline() const noexcept { return m_deadline; }

    /// An attempt that started at `started` failed with `error` (noticed at `now`). Returns
    /// false to give up.
    [[nodiscard]] bool
    on_failure(const Error& error, Clock::time_point started, Clock::time_point now) noexcept;

    /// Whether a failed attempt may succeed later.
    [[nodiscard]] static bool worth_retrying(const Error& error) noexcept;

private:
    Clock::time_point m_lost_at;
    Clock::time_point m_deadline;
    Clock::time_point m_next;
};

} // namespace viewport::client

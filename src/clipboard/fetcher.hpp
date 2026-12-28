// Asks the other computer for pieces of its offer and waits for the answers.

#pragma once

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <optional>

#include "protocol/bulk_messages.hpp"

namespace viewport::clipboard {

/// Longest wait for one piece: the source program may take a moment to produce a format.
inline constexpr std::chrono::seconds k_fetch_timeout{30};

/// Thread-safe.
class Fetcher {
public:
    /// Sends a request; false if the connection is gone.
    using Send = std::function<bool(const protocol::ClipboardFetch&)>;

    explicit Fetcher(Send send) : m_send{std::move(send)} {}

    /// Blocks until the piece arrives. std::nullopt if it cannot be had: refused, the
    /// connection closed, or no answer in time. `what.request` is filled in here.
    [[nodiscard]] std::optional<protocol::ClipboardData> fetch(protocol::ClipboardFetch what);

    /// An answer from the other computer; one that nobody waits for is dropped.
    void deliver(protocol::ClipboardData data);

    /// Fails every waiting and later fetch().
    void close() noexcept;

private:
    Send m_send;
    std::mutex m_mutex; ///< Guards everything below.
    std::condition_variable m_answered;
    std::map<std::uint32_t, std::optional<protocol::ClipboardData>> m_waiting;
    std::uint32_t m_last_request = 0;
    bool m_closed = false;
};

} // namespace viewport::clipboard

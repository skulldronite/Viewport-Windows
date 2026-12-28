// The drops offered to the other computer: what it may still ask for, how much of each it has
// fetched, and telling whoever dragged them how that is going.

#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <set>

#include "clipboard/local_offer.hpp"
#include "protocol/bulk_messages.hpp"

namespace viewport::clipboard {

enum class SentState : std::uint8_t {
    Sending,
    Saved,
    Cancelled,
    Failed,
};

struct SentDrop {
    std::uint32_t ticket = 0; ///< Whatever the sender named it with; never 0.
    SentState state = SentState::Sending;
    std::uint64_t done = 0; ///< Bytes the other computer has fetched.
    std::uint64_t total = 0;

    bool operator==(const SentDrop&) const = default;
};

/// Called on any thread; must not call back into the sharing.
using SentReport = std::function<void(const SentDrop&)>;

/// Thread-safe. A drop with ticket 0 is kept but never reported.
class SentDrops {
public:
    explicit SentDrops(SentReport report) : m_report{std::move(report)} {}

    /// False if it was cancelled while it was being listed: it must not be offered.
    [[nodiscard]] bool
    add(std::uint32_t id,
        std::uint32_t ticket,
        std::shared_ptr<LocalOffer> local,
        std::uint64_t total);
    /// What answers requests about an offer; `cancelled` says that they are to be refused.
    [[nodiscard]] std::shared_ptr<LocalOffer> find(std::uint32_t id, bool& cancelled) const;
    /// The other computer was given this many more bytes of an offer.
    void served(std::uint32_t id, std::uint64_t bytes);
    /// The other computer has finished with an offer, one way or another.
    void ended(std::uint32_t id, protocol::DropOutcome outcome);
    void cancel(std::uint32_t ticket);
    /// A drop that never got as far as being offered.
    void failed(std::uint32_t ticket) const;
    /// The connection is gone: whatever is still under way has failed.
    void fail_all();

private:
    struct Entry {
        std::uint32_t id = 0;
        SentDrop sent;
        std::shared_ptr<LocalOffer> local;
        std::uint64_t step = 0; ///< Of the progress last reported.
        bool over = false;      ///< Its end has been reported.
    };

    void tell(const SentDrop& sent) const;

    SentReport m_report;
    mutable std::mutex m_mutex; ///< Guards everything below.
    std::deque<Entry> m_entries;
    std::set<std::uint32_t> m_cancelled_early; ///< Tickets cancelled before they were added.
};

} // namespace viewport::clipboard

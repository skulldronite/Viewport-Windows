#include "clipboard/sent_drops.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <utility>
#include <vector>

#include "clipboard/local_offer.hpp"
#include "protocol/bulk_messages.hpp"

namespace viewport::clipboard {

namespace {

/// Offers kept answerable: more means the earlier ones are old.
constexpr std::size_t k_max_entries = 8;
/// Progress is reported in this many steps at most.
constexpr std::uint64_t k_steps = 200;

[[nodiscard]] SentState state_of(protocol::DropOutcome outcome) noexcept {
    switch (outcome) {
        case protocol::DropOutcome::Saved:
            return SentState::Saved;
        case protocol::DropOutcome::Cancelled:
            return SentState::Cancelled;
        case protocol::DropOutcome::Failed:
            break;
    }
    return SentState::Failed;
}

} // namespace

void SentDrops::tell(const SentDrop& sent) const {
    if (m_report && sent.ticket != 0) {
        m_report(sent);
    }
}

bool SentDrops::add(
    std::uint32_t id, std::uint32_t ticket, std::shared_ptr<LocalOffer> local, std::uint64_t total
) {
    const std::scoped_lock lock{m_mutex};
    if (m_cancelled_early.erase(ticket) != 0) {
        return false;
    }
    m_entries.push_back({
        .id = id,
        .sent = {.ticket = ticket, .total = total},
        .local = std::move(local),
    });
    if (m_entries.size() > k_max_entries) {
        m_entries.pop_front();
    }
    return true;
}

std::shared_ptr<LocalOffer> SentDrops::find(std::uint32_t id, bool& cancelled) const {
    const std::scoped_lock lock{m_mutex};
    const auto found = std::ranges::find(m_entries, id, &Entry::id);
    if (found == m_entries.end()) {
        return nullptr;
    }
    cancelled = found->sent.state == SentState::Cancelled;
    return found->local;
}

void SentDrops::served(std::uint32_t id, std::uint64_t bytes) {
    std::optional<SentDrop> news;
    {
        const std::scoped_lock lock{m_mutex};
        const auto found = std::ranges::find(m_entries, id, &Entry::id);
        if (found == m_entries.end() || found->over) {
            return;
        }
        SentDrop& sent = found->sent;
        sent.done = std::min(sent.done + bytes, sent.total);
        const std::uint64_t step = sent.total == 0 ? 0 : sent.done * k_steps / sent.total;
        if (step != found->step) {
            found->step = step;
            news = sent;
        }
    }
    if (news) {
        tell(*news);
    }
}

void SentDrops::ended(std::uint32_t id, protocol::DropOutcome outcome) {
    std::optional<SentDrop> news;
    {
        const std::scoped_lock lock{m_mutex};
        const auto found = std::ranges::find(m_entries, id, &Entry::id);
        if (found == m_entries.end() || found->over) {
            return;
        }
        found->over = true;
        found->sent.state = state_of(outcome);
        news = found->sent;
    }
    tell(*news);
}

void SentDrops::cancel(std::uint32_t ticket) {
    SentDrop news{.ticket = ticket, .state = SentState::Cancelled};
    {
        const std::scoped_lock lock{m_mutex};
        const auto found = std::ranges::find_if(m_entries, [ticket](const Entry& entry) {
            return entry.sent.ticket == ticket;
        });
        if (found == m_entries.end()) {
            m_cancelled_early.insert(ticket);
        } else if (found->over) {
            return;
        } else {
            found->over = true;
            found->sent.state = SentState::Cancelled;
            news = found->sent;
        }
    }
    tell(news);
}

void SentDrops::failed(std::uint32_t ticket) const {
    tell({.ticket = ticket, .state = SentState::Failed});
}

void SentDrops::fail_all() {
    std::vector<SentDrop> news;
    {
        const std::scoped_lock lock{m_mutex};
        for (Entry& entry : m_entries) {
            if (!entry.over) {
                entry.over = true;
                entry.sent.state = SentState::Failed;
                news.push_back(entry.sent);
            }
        }
    }
    for (const SentDrop& sent : news) {
        tell(sent);
    }
}

} // namespace viewport::clipboard

#include "host/drop/tile_progress.hpp"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <format>
#include <string>
#include <utility>
#include <vector>

#include "host/drop/tile_items.hpp"
#include "host/drop/tile_messages.hpp"

namespace viewport::host::drop {

std::uint32_t Sendings::begin(std::vector<std::filesystem::path> paths, bool listed) {
    const std::uint32_t ticket = ++m_last_ticket;
    m_sendings.emplace(ticket, Sending{.paths = std::move(paths), .listed = listed});
    m_ended.clear();
    return ticket;
}

std::vector<std::filesystem::path> Sendings::update(const TileStatus& status) {
    const auto found = m_sendings.find(status.ticket);
    if (found == m_sendings.end()) {
        return {};
    }
    std::vector<std::filesystem::path> saved;
    switch (status.state) {
        case TileState::Sending:
            found->second.done = status.done;
            found->second.total = status.total;
            return saved;
        case TileState::Saved:
            m_ended = L"Sent.";
            if (found->second.listed) {
                saved = std::move(found->second.paths);
            }
            break;
        case TileState::Cancelled:
            m_ended = L"Cancelled.";
            break;
        case TileState::Failed:
            m_ended = L"Could not be sent.";
            break;
    }
    m_sendings.erase(found);
    return saved;
}

std::vector<std::uint32_t> Sendings::tickets() const {
    std::vector<std::uint32_t> all;
    all.reserve(m_sendings.size());
    for (const auto& [ticket, sending] : m_sendings) {
        all.push_back(ticket);
    }
    return all;
}

bool Sendings::from_list() const noexcept {
    return std::ranges::any_of(m_sendings, [](const auto& entry) { return entry.second.listed; });
}

double Sendings::fraction() const noexcept {
    std::uint64_t done = 0;
    std::uint64_t total = 0;
    for (const auto& [ticket, sending] : m_sendings) {
        done += sending.done;
        total += sending.total;
    }
    return total == 0 ? 0.0 : static_cast<double>(done) / static_cast<double>(total);
}

std::wstring Sendings::line() const {
    if (m_sendings.empty()) {
        return m_ended;
    }
    std::uint64_t done = 0;
    std::uint64_t total = 0;
    for (const auto& [ticket, sending] : m_sendings) {
        done += sending.done;
        total += sending.total;
    }
    if (total == 0) {
        return L"Preparing...";
    }
    return std::format(L"Sending: {} of {}", format_size(done), format_size(total));
}

} // namespace viewport::host::drop

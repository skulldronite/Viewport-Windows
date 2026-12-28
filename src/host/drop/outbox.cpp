#include "host/drop/outbox.hpp"

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <mutex>
#include <utility>
#include <vector>

#include "host/drop/tile_messages.hpp"

namespace viewport::host::drop {

void Outbox::keep(std::vector<std::filesystem::path> list) {
    const std::scoped_lock lock{m_mutex};
    m_list = std::move(list);
}

void Outbox::begin(const SendRequest& request) {
    const std::scoped_lock lock{m_mutex};
    m_sendings.add(request.ticket, request.paths, request.listed);
}

void Outbox::update(const TileStatus& status) {
    const std::scoped_lock lock{m_mutex};
    const auto saved = m_sendings.update(status);
    std::erase_if(m_list, [&saved](const std::filesystem::path& path) {
        return std::ranges::contains(saved, path);
    });
}

Restore Outbox::state() const {
    const std::scoped_lock lock{m_mutex};
    return {
        .last_ticket = m_sendings.last_ticket(),
        .front = false,
        .list = m_list,
        .sendings = m_sendings.pending(),
    };
}

bool Outbox::sending() const {
    const std::scoped_lock lock{m_mutex};
    return m_sendings.active();
}

std::size_t Outbox::unsent() const {
    const std::scoped_lock lock{m_mutex};
    return m_sendings.unsent(m_list);
}

} // namespace viewport::host::drop

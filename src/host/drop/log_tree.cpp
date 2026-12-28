#include "host/drop/log_tree.hpp"

#include <cstddef>
#include <optional>
#include <utility>
#include <vector>

namespace viewport::host::drop {

void LogTree::set_top(std::vector<LogRow> rows) {
    m_top = std::move(rows);
    rebuild();
}

void LogTree::set_children(LogKey folder, std::vector<LogRow> rows) {
    m_children.insert_or_assign(folder, std::move(rows));
    rebuild();
}

std::optional<LogKey> LogTree::toggle(std::size_t index) {
    if (index >= m_shown.size() || !m_shown.at(index).row.folder) {
        return std::nullopt;
    }
    const LogKey key = m_shown.at(index).row.key;
    const bool opened = m_open.erase(key) == 0;
    if (opened) {
        m_open.insert(key);
    }
    rebuild();
    if (opened && !m_children.contains(key)) {
        return key;
    }
    return std::nullopt;
}

void LogTree::rebuild() {
    m_shown.clear();
    append(m_top, 0);
}

// NOLINTNEXTLINE(misc-no-recursion)
void LogTree::append(const std::vector<LogRow>& rows, int depth) {
    for (const LogRow& row : rows) {
        const bool open = row.folder && m_open.contains(row.key);
        m_shown.push_back({.row = row, .depth = depth, .open = open});
        if (!open) {
            continue;
        }
        if (const auto inside = m_children.find(row.key); inside != m_children.end()) {
            append(inside->second, depth + 1);
        }
    }
}

} // namespace viewport::host::drop

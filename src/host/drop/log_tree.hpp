// The send log as the tile shows it: folders closed until opened, their content asked for then.

#pragma once

#include <cstddef>
#include <map>
#include <optional>
#include <set>
#include <vector>

#include "host/drop/log_row.hpp"

namespace viewport::host::drop {

class LogTree {
public:
    struct Shown {
        LogRow row;
        int depth = 0;
        bool open = false;
    };

    /// The top of the log, anew. Open folders stay open.
    void set_top(std::vector<LogRow> rows);
    /// What is inside a folder.
    void set_children(LogKey folder, std::vector<LogRow> rows);
    /// Opens or closes the folder in this row; nothing for a file. The folder whose content is
    /// now wanted and not yet known.
    [[nodiscard]] std::optional<LogKey> toggle(std::size_t index);

    [[nodiscard]] const std::vector<Shown>& shown() const noexcept { return m_shown; }

private:
    void rebuild();
    void append(const std::vector<LogRow>& rows, int depth);

    std::vector<LogRow> m_top;
    std::map<LogKey, std::vector<LogRow>> m_children;
    std::set<LogKey> m_open;
    std::vector<Shown> m_shown;
};

} // namespace viewport::host::drop

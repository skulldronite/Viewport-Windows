// Everything sent through the "Send To PC" window while the host window runs. Held in memory
// only, by the host window: it outlasts the tile and the connection, and is never written down.

#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <span>
#include <string>
#include <vector>

#include "host/drop/log_row.hpp"
#include "protocol/bulk_messages.hpp"

namespace viewport::host::drop {

/// Thread-safe.
class SendLog {
public:
    /// A sending begins; until listed() tells more, its items are only names. `time` is a
    /// Windows FILETIME.
    void
    begin(std::uint32_t ticket, std::span<const std::filesystem::path> paths, std::uint64_t time);
    /// What the latest sending of this ticket consists of.
    void listed(std::uint32_t ticket, std::span<const protocol::OfferedFile> files);
    /// How it fares, or ended.
    void set_state(std::uint32_t ticket, TileState state);

    /// A row for each item sent, the latest sending first.
    [[nodiscard]] std::vector<LogRow> top() const;
    /// The rows inside a folder.
    [[nodiscard]] std::vector<LogRow> children(LogKey folder) const;

private:
    struct Node {
        std::wstring name;
        std::uint32_t parent = k_no_node;
        std::uint64_t size = 0; ///< Of a folder: of all its files.
        std::uint32_t files = 0;
        bool folder = false;
    };
    struct Sending {
        std::uint32_t ticket = 0;
        std::uint64_t time = 0;
        TileState state = TileState::Sending;
        bool sized = false;
        std::vector<Node> nodes;
    };

    [[nodiscard]] Sending* latest(std::uint32_t ticket) noexcept;
    [[nodiscard]] static LogRow
    row(const Sending& sending, std::uint32_t number, std::uint32_t node);

    mutable std::mutex m_mutex;      ///< Guards m_sendings.
    std::vector<Sending> m_sendings; ///< A sending's number is its place here, from 1.
};

} // namespace viewport::host::drop

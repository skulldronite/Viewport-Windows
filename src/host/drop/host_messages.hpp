// What the host window tells the tile: how a sending fares, rows of the send log, what it has
// kept for a window that opens, or that the user asked for the window. Both ends are one build on
// one PC.

#pragma once

#include <cstddef>
#include <optional>
#include <span>
#include <vector>

#include "host/drop/log_row.hpp"
#include "host/drop/tile_messages.hpp"

namespace viewport::host::drop {

/// The rows inside `folder`, or the top of the log.
struct LogRows {
    LogKey folder;
    std::vector<LogRow> rows;
};

struct HostMessage {
    std::optional<TileStatus> status;
    std::optional<LogRows> log;
    std::optional<Restore> restore;
    bool front = false; ///< Bring the window forward.
};

[[nodiscard]] std::vector<std::byte> write_status(const TileStatus& status);
[[nodiscard]] std::vector<std::byte> write_rows(const LogRows& log);
[[nodiscard]] std::vector<std::byte> write_restore(const Restore& restore);
[[nodiscard]] std::vector<std::byte> write_front();
/// No member is set if the message is not well formed.
[[nodiscard]] HostMessage read_host_message(std::span<const std::byte> message);

} // namespace viewport::host::drop

// What the host window tells the tile: how a sending fares, or rows of the send log. Both ends
// are one build on one PC.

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
};

[[nodiscard]] std::vector<std::byte> write_status(const TileStatus& status);
[[nodiscard]] std::vector<std::byte> write_rows(const LogRows& log);
/// Neither member is set if the message is not well formed.
[[nodiscard]] HostMessage read_host_message(std::span<const std::byte> message);

} // namespace viewport::host::drop

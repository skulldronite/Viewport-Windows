// A row of the send log, as it crosses from the host window to the tile.

#pragma once

#include <cstdint>
#include <string>

#include "host/drop/tile_messages.hpp"

namespace viewport::host::drop {

/// No node: the top of the log.
inline constexpr std::uint32_t k_no_node = 0xFFFF'FFFFU;

/// Names a folder of the log. Sendings are numbered from 1; {0, k_no_node} is the whole log.
struct LogKey {
    std::uint32_t sending = 0;
    std::uint32_t node = k_no_node;

    auto operator<=>(const LogKey&) const = default;
};

struct LogRow {
    LogKey key;
    bool folder = false;
    bool sized = false; ///< false: size and files are not known.
    std::uint64_t size = 0;
    std::uint32_t files = 0; ///< In a folder.
    std::uint64_t time = 0;  ///< When it was sent, as a FILETIME.
    TileState state = TileState::Sending;
    std::wstring name;

    bool operator==(const LogRow&) const = default;
};

} // namespace viewport::host::drop

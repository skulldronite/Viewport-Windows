// What the "Send To PC" window would lose when it closes, kept by the host window: its list and
// what is being sent. In memory only, so it goes when Viewport Host closes.

#pragma once

#include <cstddef>
#include <filesystem>
#include <mutex>
#include <vector>

#include "host/drop/tile_messages.hpp"
#include "host/drop/tile_progress.hpp"

namespace viewport::host::drop {

/// Thread-safe.
class Outbox {
public:
    /// The window's list is now this.
    void keep(std::vector<std::filesystem::path> list);
    /// The window asked for this to be sent.
    void begin(const SendRequest& request);
    /// How a sending fares; what was saved from the list leaves it, window or no window.
    void update(const TileStatus& status);

    /// For a window that opens.
    [[nodiscard]] Restore state() const;
    [[nodiscard]] bool sending() const;
    /// Items on the list that are not on their way.
    [[nodiscard]] std::size_t unsent() const;

private:
    mutable std::mutex m_mutex; ///< Guards everything below.
    std::vector<std::filesystem::path> m_list;
    Sendings m_sendings;
};

} // namespace viewport::host::drop

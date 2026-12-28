// What has been sent and not yet heard the end of: the "Send To PC" window keeps it to show it,
// the host window to hand it to that window when it opens again.

#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <span>
#include <string>
#include <vector>

#include "host/drop/tile_messages.hpp"

namespace viewport::host::drop {

class Sendings {
public:
    /// A ticket for these paths; `listed` says that they are to leave the list once saved.
    [[nodiscard]] std::uint32_t begin(std::vector<std::filesystem::path> paths, bool listed);
    /// The same for a ticket chosen elsewhere.
    void add(std::uint32_t ticket, std::vector<std::filesystem::path> paths, bool listed);
    /// Takes up sendings that are under way already, and numbers on after `used_up_to`.
    void restore(std::uint32_t used_up_to, const std::vector<PendingSend>& under_way);
    /// Takes in what the host said. The paths to take off the list, if it was saved.
    std::vector<std::filesystem::path> update(const TileStatus& status);

    [[nodiscard]] std::vector<std::uint32_t> tickets() const;
    [[nodiscard]] std::vector<PendingSend> pending() const;
    [[nodiscard]] std::uint32_t last_ticket() const noexcept { return m_last_ticket; }
    /// How many of the items on `list` are not on their way.
    [[nodiscard]] std::size_t unsent(std::span<const std::filesystem::path> list) const;
    [[nodiscard]] bool active() const noexcept { return !m_sendings.empty(); }
    /// Whether something from the list is on its way.
    [[nodiscard]] bool from_list() const noexcept;
    /// How far all of them are together, from 0 to 1.
    [[nodiscard]] double fraction() const noexcept;
    /// One line saying what is going on, or how the last one ended.
    [[nodiscard]] std::wstring line() const;

private:
    struct Sending {
        std::vector<std::filesystem::path> paths;
        bool listed = false;
        std::uint64_t done = 0;
        std::uint64_t total = 0;
    };

    std::map<std::uint32_t, Sending> m_sendings;
    std::uint32_t m_last_ticket = 0;
    std::wstring m_ended; ///< How the last one ended.
};

} // namespace viewport::host::drop

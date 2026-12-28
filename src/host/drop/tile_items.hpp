// What waits in the "Send To PC" window: the files and folders chosen, with their sizes.

#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <set>
#include <span>
#include <stop_token>
#include <string>
#include <vector>

namespace viewport::host::drop {

struct ItemSize {
    std::uint64_t bytes = 0;
    std::uint64_t files = 0; ///< In a folder, however deep; 1 for a file.
    bool folder = false;

    bool operator==(const ItemSize&) const = default;
};

/// Looks at a file, or counts what is under a folder; links and junctions are not followed.
/// What cannot be read is not counted.
[[nodiscard]] ItemSize measure(const std::filesystem::path& path, const std::stop_token& stop);

struct Item {
    std::filesystem::path path;
    ItemSize size;
    bool measured = false;
};

/// The chosen items, each only once (names are compared as Windows does, without case).
class ItemList {
public:
    /// False if it is in the list already.
    bool add(const std::filesystem::path& path);
    void remove(std::size_t index);
    /// Removes those of `unwanted` that are in the list.
    void remove(std::span<const std::filesystem::path> unwanted);
    /// Ignored if the item has been removed meanwhile.
    void measured(const std::filesystem::path& path, const ItemSize& size);

    [[nodiscard]] const std::vector<Item>& items() const noexcept { return m_items; }
    [[nodiscard]] std::vector<std::filesystem::path> paths() const;

private:
    std::vector<Item> m_items;
    std::set<std::wstring> m_names; ///< Of m_items, in upper case.
};

/// "512 bytes", "3.4 MB": 1024 to a step, one decimal from KB on.
[[nodiscard]] std::wstring format_size(std::uint64_t bytes);

/// The size column of an item: its size, and for a folder how many files it holds.
[[nodiscard]] std::wstring describe(const Item& item);

} // namespace viewport::host::drop

#include "host/drop/tile_items.hpp"

#include <windows.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <iterator>
#include <set>
#include <span>
#include <stop_token>
#include <string>
#include <system_error>
#include <vector>

namespace viewport::host::drop {

namespace {

[[nodiscard]] std::wstring upper(const std::filesystem::path& path) {
    std::wstring text = path.native();
    CharUpperBuffW(text.data(), static_cast<DWORD>(text.size()));
    return text;
}

void count(const std::filesystem::directory_entry& entry, ItemSize& size) {
    std::error_code error;
    if (entry.is_regular_file(error)) {
        const std::uintmax_t bytes = entry.file_size(error);
        ++size.files;
        size.bytes += error ? 0 : bytes;
    }
}

} // namespace

ItemSize measure(const std::filesystem::path& path, const std::stop_token& stop) {
    namespace fs = std::filesystem;
    ItemSize size;
    std::error_code error;
    const fs::directory_entry root{path, error};
    size.folder = !error && root.is_directory(error);
    if (!size.folder) {
        count(root, size);
        return size;
    }
    fs::recursive_directory_iterator next{
        path, fs::directory_options::skip_permission_denied, error
    };
    for (; !error && next != fs::recursive_directory_iterator{}; next.increment(error)) {
        if (stop.stop_requested()) {
            break;
        }
        std::error_code unreadable;
        const auto kind = next->symlink_status(unreadable).type();
        if (kind == fs::file_type::symlink || kind == fs::file_type::junction) {
            next.disable_recursion_pending();
        } else {
            count(*next, size);
        }
    }
    return size;
}

bool ItemList::add(const std::filesystem::path& path) {
    if (!m_names.insert(upper(path)).second) {
        return false;
    }
    m_items.push_back({.path = path, .size = {}, .measured = false});
    return true;
}

void ItemList::remove(std::size_t index) {
    if (index >= m_items.size()) {
        return;
    }
    const auto at = m_items.begin() + static_cast<std::ptrdiff_t>(index);
    m_names.erase(upper(at->path));
    m_items.erase(at);
}

void ItemList::remove(std::span<const std::filesystem::path> unwanted) {
    std::set<std::wstring> gone;
    std::ranges::transform(unwanted, std::inserter(gone, gone.end()), &upper);
    std::erase_if(m_items, [&gone](const Item& item) { return gone.contains(upper(item.path)); });
    for (const auto& name : gone) {
        m_names.erase(name);
    }
}

void ItemList::measured(const std::filesystem::path& path, const ItemSize& size) {
    const auto found = std::ranges::find(m_items, path, &Item::path);
    if (found != m_items.end()) {
        found->size = size;
        found->measured = true;
    }
}

std::vector<std::filesystem::path> ItemList::paths() const {
    std::vector<std::filesystem::path> all;
    all.reserve(m_items.size());
    std::ranges::transform(m_items, std::back_inserter(all), &Item::path);
    return all;
}

std::wstring format_size(std::uint64_t bytes) {
    constexpr std::uint64_t k_step = 1024;
    if (bytes < k_step) {
        return std::format(L"{} bytes", bytes);
    }
    constexpr std::array<const wchar_t*, 4> k_units{L"KB", L"MB", L"GB", L"TB"};
    double value = static_cast<double>(bytes) / k_step;
    std::size_t unit = 0;
    while (value >= k_step && unit + 1 < k_units.size()) {
        value /= k_step;
        ++unit;
    }
    return std::format(L"{:.1f} {}", value, k_units.at(unit));
}

std::wstring describe(const Item& item) {
    if (!item.measured) {
        return L"counting...";
    }
    if (!item.size.folder) {
        return format_size(item.size.bytes);
    }
    const wchar_t* const word = item.size.files == 1 ? L"file" : L"files";
    return std::format(L"{} {}, {}", item.size.files, word, format_size(item.size.bytes));
}

} // namespace viewport::host::drop

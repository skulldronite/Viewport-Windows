#include "host/drop/dropped_paths.hpp"

#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace viewport::host::drop {

std::wstring write_dropped(std::span<const std::filesystem::path> paths) {
    std::wstring message;
    for (const auto& path : paths) {
        message += path.native();
        message += L'\0';
        if (message.size() > k_max_dropped_characters) {
            return {};
        }
    }
    return message;
}

std::vector<std::filesystem::path> read_dropped(std::wstring_view message) {
    if (message.empty() || message.back() != L'\0' || message.size() > k_max_dropped_characters) {
        return {};
    }
    std::vector<std::filesystem::path> paths;
    while (!message.empty()) {
        const auto end = message.find(L'\0');
        std::filesystem::path path{message.substr(0, end)};
        if (!path.is_absolute()) {
            return {};
        }
        paths.push_back(std::move(path));
        message.remove_prefix(end + 1);
    }
    return paths;
}

} // namespace viewport::host::drop

#include "clipboard/file_list.hpp"

#include <windows.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iterator>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "common/log.hpp"
#include "common/text.hpp"
#include "protocol/bulk_messages.hpp"
#include "protocol/offered_path.hpp"

namespace viewport::clipboard {

namespace {

/// Room the names may take, so that the offer stays below the largest bulk message.
constexpr std::size_t k_max_name_bytes = std::size_t{32} * 1024U * 1024U;

struct Pending {
    std::filesystem::path source;
    std::wstring name; ///< Relative to what was copied.
};

[[nodiscard]] std::uint64_t joined(DWORD high, DWORD low) noexcept {
    constexpr unsigned k_half = 32;
    return (std::uint64_t{high} << k_half) | low;
}

[[nodiscard]] bool is_link(const std::filesystem::path& path) {
    std::error_code error;
    const auto type = std::filesystem::symlink_status(path, error).type();
    return error || type == std::filesystem::file_type::symlink
           || type == std::filesystem::file_type::junction;
}

/// Adds the content of `folder` to what is still to be looked at, so that it comes next. What
/// cannot be read of it is left out.
void add_content(const Pending& folder, std::vector<Pending>& pending) {
    try {
        std::ranges::transform(
            std::filesystem::directory_iterator{folder.source},
            std::back_inserter(pending),
            [&folder](const std::filesystem::directory_entry& entry) {
                return Pending{
                    .source = entry.path(),
                    .name = folder.name + L'\\' + entry.path().filename().wstring(),
                };
            }
        );
    } catch (const std::filesystem::filesystem_error& failure) {
        log::debug("a folder could not be listed: {}", failure.what());
    }
}

} // namespace

std::optional<FileList> list_files(std::span<const std::filesystem::path> roots) {
    std::vector<Pending> pending;
    std::ranges::transform(
        std::views::reverse(roots),
        std::back_inserter(pending),
        [](const std::filesystem::path& root) {
            return Pending{.source = root, .name = root.filename().wstring()};
        }
    );
    FileList list;
    std::size_t name_bytes = 0;
    while (!pending.empty()) {
        const Pending next = std::move(pending.back());
        pending.pop_back();
        const auto name = to_utf8(next.name);
        WIN32_FILE_ATTRIBUTE_DATA found{};
        if (!name || !protocol::is_safe_offered_path(*name) || is_link(next.source)
            || GetFileAttributesExW(next.source.c_str(), GetFileExInfoStandard, &found) == FALSE) {
            continue;
        }
        const bool directory = (found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        list.files.push_back({
            .path = *name,
            .size = directory ? 0 : joined(found.nFileSizeHigh, found.nFileSizeLow),
            .modified =
                joined(found.ftLastWriteTime.dwHighDateTime, found.ftLastWriteTime.dwLowDateTime),
            .directory = directory,
        });
        list.sources.push_back(next.source);
        name_bytes += name->size();
        if (directory) {
            add_content(next, pending);
        }
        if (list.files.size() + pending.size() > protocol::k_max_offered_files
            || name_bytes > k_max_name_bytes) {
            return std::nullopt;
        }
    }
    return list;
}

} // namespace viewport::clipboard

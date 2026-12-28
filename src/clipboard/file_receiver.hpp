// Saves dragged and dropped files and folders under a destination folder.
//
// Nothing that exists is ever overwritten: a name that is taken gets " (2)", " (3)", ... as in
// Explorer. If the transfer fails or is cancelled, what it created is removed again.

#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string_view>

#include "protocol/bulk_messages.hpp"

namespace viewport::clipboard {

/// A piece of the offered file at `index`; std::nullopt if it cannot be had.
using FetchPiece = std::function<std::optional<protocol::ClipboardData>(
    std::uint32_t index, std::uint64_t offset, std::uint32_t length
)>;

/// Told how far the transfer is; false cancels it.
using SaveProgress =
    std::function<bool(std::uint64_t done, std::uint64_t total, std::wstring_view name)>;

enum class SaveResult : std::uint8_t {
    Saved,
    Cancelled,
    Failed,
};

/// `files` must have safe paths (offered_path.hpp), with every folder before its content, as a
/// decoded offer has. `destination` must exist.
[[nodiscard]] SaveResult save_files(
    std::span<const protocol::OfferedFile> files,
    const std::filesystem::path& destination,
    const FetchPiece& fetch,
    const SaveProgress& progress
);

} // namespace viewport::clipboard

// The files and folders behind a copy, as they are offered to the other computer.

#pragma once

#include <filesystem>
#include <optional>
#include <span>
#include <vector>

#include "protocol/bulk_messages.hpp"

namespace viewport::clipboard {

struct FileList {
    std::vector<protocol::OfferedFile> files;   ///< Folders before what is in them.
    std::vector<std::filesystem::path> sources; ///< Where each of `files` is, same order.
};

/// Everything under `roots` (what was selected when copying). Links and junctions are not
/// followed, and names that cannot be offered (offered_path.hpp) are left out. std::nullopt if
/// there is more than one offer can hold.
[[nodiscard]] std::optional<FileList> list_files(std::span<const std::filesystem::path> roots);

} // namespace viewport::clipboard

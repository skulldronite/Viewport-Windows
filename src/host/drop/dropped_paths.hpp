// What the drop tile sends the host window for one drop: the paths, each ended by a NUL.

#pragma once

#include <filesystem>
#include <span>
#include <string>
#include <vector>

namespace viewport::host::drop {

/// Longest message either end accepts, in characters.
inline constexpr std::size_t k_max_dropped_characters = std::size_t{4} * 1024U * 1024U;

/// std::nullopt-like: empty if the paths do not fit in one message.
[[nodiscard]] std::wstring write_dropped(std::span<const std::filesystem::path> paths);

/// The paths of a message; empty if it is not well formed or names anything but full paths.
[[nodiscard]] std::vector<std::filesystem::path> read_dropped(std::wstring_view message);

} // namespace viewport::host::drop

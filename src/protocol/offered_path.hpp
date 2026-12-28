// Which file names the other computer may offer for pasting.
//
// A pasted file is created by Explorer under the folder the user chose, from a name that came
// over the network. Only plain relative paths are accepted: nothing that could leave that
// folder, name a device or a hidden stream, or be changed by Windows into something else.

#pragma once

#include <string_view>

namespace viewport::protocol {

/// Explorer's limit for a pasted name, including folders: MAX_PATH less the terminator.
inline constexpr std::size_t k_max_offered_path_units = 259;

/// Whether `path` (UTF-8, folders separated by backslashes) is safe to create below a folder.
/// Refused: absolute and drive paths, "." and "..", empty parts, forward slashes, colons
/// (alternate data streams), characters Windows forbids, trailing dots or spaces, device names
/// (CON, NUL, COM1...), invalid UTF-8 and paths over k_max_offered_path_units.
[[nodiscard]] bool is_safe_offered_path(std::string_view path);

} // namespace viewport::protocol

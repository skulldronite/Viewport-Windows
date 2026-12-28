// Windows' own dialog for choosing what to send.

#pragma once

#include <windows.h>

#include <cstdint>
#include <filesystem>
#include <vector>

namespace viewport::host::drop {

enum class Pick : std::uint8_t {
    Files,
    Folders,
};

/// The files, or the folders, the user picked; several at once are allowed. Empty if the dialog
/// was closed or could not be shown. Needs COM on this thread.
[[nodiscard]] std::vector<std::filesystem::path> pick_items(HWND owner, Pick what);

} // namespace viewport::host::drop

// What the "Send To PC" window remembers, in %APPDATA%\Viewport\droptile.ini.

#pragma once

#include <filesystem>

namespace viewport::host::drop {

struct TileSettings {
    /// Send what is dragged onto the window at once, instead of putting it on the list.
    bool send_dragged_at_once = false;

    bool operator==(const TileSettings&) const = default;
};

/// Empty if the user has no such folder.
[[nodiscard]] std::filesystem::path tile_settings_path();

/// The defaults if there is no such file, or it cannot be read.
[[nodiscard]] TileSettings load_tile_settings(const std::filesystem::path& file);

/// A failure is logged, never fatal.
void save_tile_settings(const std::filesystem::path& file, const TileSettings& settings);

} // namespace viewport::host::drop

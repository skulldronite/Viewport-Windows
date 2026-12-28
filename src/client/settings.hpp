// The client's remembered preferences, kept in %APPDATA%\Viewport\client.ini.
//
// The file holds one "name=value" line per setting. Unknown lines are ignored and missing ones
// keep their defaults, so older and newer versions of the client can share the file.

#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "client/saved_pcs.hpp"
#include "client/stream_quality.hpp"

namespace viewport::client {

struct ClientSettings {
    /// Stop this laptop from sleeping while a stream is shown or being reconnected.
    bool keep_awake = true;
    /// Play the PC's sound on this laptop.
    bool audio = true;
    /// Share the clipboard with the PC while connected.
    protocol::ClipboardMode clipboard = protocol::ClipboardMode::TextAndImages;
    /// With the "Everything" clipboard: send copied files before they are pasted.
    bool send_copies_at_once = false;
    /// Give the PC's "Send To PC" tile a taskbar icon of its own.
    bool separate_tile_icon = false;
    /// Show a PC screen smaller than the window pixel for pixel instead of stretched.
    bool never_enlarge = false;
    /// Picture size and bitrate to ask the PC for.
    StreamQuality quality;
    /// The PCs connected to before, the last used first.
    std::vector<SavedPc> pcs;

    bool operator==(const ClientSettings&) const = default;
};

[[nodiscard]] ClientSettings parse_settings(std::string_view text);
[[nodiscard]] std::string format_settings(const ClientSettings& settings);

/// The saved settings, or the defaults if there are none (or they cannot be read).
[[nodiscard]] ClientSettings load_settings();

/// Saves the settings; a failure is logged, never fatal.
void save_settings(const ClientSettings& settings);

} // namespace viewport::client

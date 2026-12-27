// Gives this PC's screen the client's resolution and zoom for a session, and puts it back.
//
// Windows undoes the resolution by itself if the host dies, but not the zoom. So before changing
// anything the old zoom is written to a small file, which the next start of the host reads.
// Use from one thread at a time.

#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

#include "common/error.hpp"

namespace viewport::host {

/// The note's text for the zoom to restore, and back; std::nullopt if it is not a zoom level.
[[nodiscard]] std::string format_restore_note(std::uint16_t scale_percent);
[[nodiscard]] std::optional<std::uint16_t> parse_restore_note(std::string_view text) noexcept;

class DisplayMatcher {
public:
    /// `note` is where the old zoom is kept. Restores at once if a note is left from a run that
    /// ended without restoring.
    explicit DisplayMatcher(std::filesystem::path note);

    DisplayMatcher(const DisplayMatcher&) = delete;
    DisplayMatcher& operator=(const DisplayMatcher&) = delete;
    DisplayMatcher(DisplayMatcher&&) = delete;
    DisplayMatcher& operator=(DisplayMatcher&&) = delete;
    ~DisplayMatcher();

    /// Switches the primary display to this size and zoom. A zoom that cannot be changed is only
    /// logged; an error means the resolution stayed as it was.
    [[nodiscard]] Status apply(std::uint16_t width, std::uint16_t height, std::uint16_t scale);

    /// Puts back what apply changed; does nothing if it changed nothing.
    void restore();

private:
    std::filesystem::path m_note;
    bool m_mode_changed = false; ///< The resolution is ours, with or without a note.
};

/// %LOCALAPPDATA%\Viewport\display-restore.ini
[[nodiscard]] Result<std::filesystem::path> default_restore_note();

} // namespace viewport::host

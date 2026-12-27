// The primary display's resolution, changed only for as long as this process runs.

#pragma once

#include <windows.h>

#include <cstdint>
#include <optional>
#include <span>
#include <string>

#include "common/error.hpp"

namespace viewport::host {

struct DisplayMode {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t frequency = 0; ///< Hz.

    bool operator==(const DisplayMode&) const = default;
};

/// The offered mode of exactly this size: 60 Hz if there is one, else the fastest.
[[nodiscard]] std::optional<DisplayMode> choose_mode(
    std::span<const DisplayMode> offered, std::uint32_t width, std::uint32_t height
) noexcept;

/// The primary display's device name, as in "\\.\DISPLAY1".
[[nodiscard]] Result<std::wstring> primary_display_name();

/// Switches `device` to that size. Windows does not save the mode: it is undone by
/// restore_display_mode, a restart, or the end of this process.
[[nodiscard]] Status
set_display_mode(const std::wstring& device, std::uint32_t width, std::uint32_t height);

/// Puts `device` back into the mode Windows has saved for it.
[[nodiscard]] Status restore_display_mode(const std::wstring& device);

} // namespace viewport::host

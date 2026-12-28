// Where on this PC something dropped at a point of its screen belongs: the desktop, the folder
// an Explorer window shows, a folder icon in either, or else Downloads.

#pragma once

#include <windows.h>

#include <cstdint>
#include <filesystem>

namespace viewport::host::drop {

/// The screen pixel of a MouseMove position on the display at `monitor`.
[[nodiscard]] POINT pointed_pixel(const RECT& monitor, std::uint16_t x, std::uint16_t y) noexcept;

/// `folder` / `item` if `item` is a plain name of an existing folder in it, else `folder`.
[[nodiscard]] std::filesystem::path
into_item(const std::filesystem::path& folder, const std::filesystem::path& item);

/// The folder for a drop at (x, y) on the primary display; empty if even Downloads is unknown.
/// The thread must have initialised COM.
[[nodiscard]] std::filesystem::path drop_destination(std::uint16_t x, std::uint16_t y);

} // namespace viewport::host::drop

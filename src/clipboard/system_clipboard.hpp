// Reading and writing the Windows clipboard of the calling thread's window station.
//
// Content that a program marked as private, the way password managers do, is never read. Text
// wins over a picture when a program offers both (spreadsheets and word processors do). Files
// and other formats are not shared.

#pragma once

#include <windows.h>

#include <optional>

#include "clipboard/clipboard_item.hpp"

namespace viewport::clipboard {

/// What is on the clipboard now; std::nullopt if it is private, too large, neither text nor a
/// picture, or the clipboard stays locked by another program. `window` belongs to this thread.
[[nodiscard]] std::optional<ClipboardItem> read_clipboard(HWND window);

/// Replaces the clipboard's content, making `window` its owner. False if that failed.
bool write_clipboard(HWND window, const ClipboardItem& item);

} // namespace viewport::clipboard

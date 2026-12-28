// A window shown over another that takes no input meanwhile, without a dialog template.

#pragma once

#include <windows.h>

namespace viewport::ui {

/// Moves `window` to the middle of `owner`, kept on the screen's work area.
void center_over(HWND window, HWND owner) noexcept;

/// Shows `window` and handles messages (with Tab, Enter and Escape as in a dialog) until it is
/// destroyed. `owner` is disabled for that time.
void run_modal(HWND owner, HWND window) noexcept;

/// Destroys a window run_modal() is showing, giving its owner the input back first so that it
/// comes to the front again.
void close_modal(HWND window) noexcept;

} // namespace viewport::ui

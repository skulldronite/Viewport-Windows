// Dark mode for the classic Win32 windows, following the Windows app theme while running.
//
// Only documented interfaces are used: the dark title bar is a DWM attribute, labels and fields
// take their colours from WM_CTLCOLOR*, buttons, checkboxes and sliders are custom drawn, and
// edit and combo boxes are painted by a subclass. In the light theme (and with a high-contrast
// theme) every control keeps the look Windows gives it.
//
// All functions belong to the thread that owns the windows.

#pragma once

#include <windows.h>

#include <optional>

namespace viewport::ui::theme {

/// Whether the dark look is in use.
[[nodiscard]] bool dark() noexcept;

/// Themes a window and the controls it has now. Call after creating them.
void attach(HWND window) noexcept;

/// Gives a top-level window the title bar of the current theme.
void apply_title_bar(HWND window) noexcept;

/// Call with every message of an attached window, before handling it. A value is the message's
/// result; std::nullopt leaves the message to the window.
[[nodiscard]] std::optional<LRESULT>
on_message(HWND window, UINT message, WPARAM wparam, LPARAM lparam) noexcept;

/// Follows a theme change announced to `window` (also done by on_message).
void follow_changes(HWND window, UINT message, LPARAM lparam) noexcept;

/// The colour that marks something out, in the current theme.
[[nodiscard]] COLORREF accent() noexcept;

/// The colours for a list whose rows the window draws itself, in the current theme.
struct ListColours {
    COLORREF back = 0;
    COLORREF selected = 0;
    COLORREF text = 0;
    COLORREF selected_text = 0;
    COLORREF muted = 0;
};
[[nodiscard]] ListColours list_colours() noexcept;

/// Draws a label in the secondary text colour.
void set_muted(HWND label) noexcept;

} // namespace viewport::ui::theme

// The "about this program" button: an i in a circle, drawn from shapes so that it is crisp at
// any scaling. It is an owner-drawn button; theme::on_message draws it, so the window it is on
// only has to create it and handle its BN_CLICKED.

#pragma once

#include <windows.h>

namespace viewport::ui {

/// How the button looks at the moment.
struct InfoIconState {
    bool hot = false;     ///< The mouse is over it.
    bool pressed = false; ///< It is being clicked.
    bool focused = false; ///< It has the keyboard, and Windows is showing focus.
    bool dark = false;    ///< Dark theme; otherwise the system's own colours.
};

/// Draws the icon over `area`, background included.
void draw_info_icon(HDC device, const RECT& area, InfoIconState state) noexcept;

/// Creates the button on `parent`; position it with move(), as a square.
[[nodiscard]] HWND create_info_button(HWND parent, int id) noexcept;

/// For WM_DRAWITEM: draws `item` if it is an info button, and says whether it was.
[[nodiscard]] bool draw_info_button(const DRAWITEMSTRUCT& item, bool dark) noexcept;

} // namespace viewport::ui

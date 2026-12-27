// The dark theme's colours and the painting helpers its parts share.

#pragma once

#include <windows.h>

#include <commctrl.h>

namespace viewport::ui::theme {

inline constexpr COLORREF k_window = RGB(32, 32, 32);
inline constexpr COLORREF k_field = RGB(45, 45, 45);
inline constexpr COLORREF k_button = RGB(55, 55, 55);
inline constexpr COLORREF k_button_hot = RGB(70, 70, 70);
inline constexpr COLORREF k_button_pressed = RGB(90, 90, 90);
inline constexpr COLORREF k_border = RGB(120, 120, 120);
inline constexpr COLORREF k_border_disabled = RGB(75, 75, 75);
inline constexpr COLORREF k_text = RGB(240, 240, 240);
inline constexpr COLORREF k_text_muted = RGB(175, 175, 175);
inline constexpr COLORREF k_text_disabled = RGB(135, 135, 135);
/// The light blue Windows uses for accents on dark surfaces.
inline constexpr COLORREF k_accent = RGB(96, 205, 255);

/// Fills without a brush to own (uses the device context's own brush).
void fill(HDC device, const RECT& area, COLORREF colour) noexcept;
/// A one-pixel outline.
void frame(HDC device, const RECT& area, COLORREF colour) noexcept;

/// NM_CUSTOMDRAW of a button, checkbox or slider in the dark theme.
[[nodiscard]] LRESULT draw_control(const NMCUSTOMDRAW& draw) noexcept;

/// Subclasses an edit or combo box, and keeps its theming in step with the current theme.
void attach_field(HWND control) noexcept;

} // namespace viewport::ui::theme

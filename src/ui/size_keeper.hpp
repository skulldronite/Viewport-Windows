// Keeps a top-level window the right size when the display's scaling or resolution changes.
//
// The size is worked out from the window's own design size at its current DPI, not taken from
// the rectangle Windows suggests: when the scaling changes twice in quick succession (a
// resolution change followed by a scale change) that can leave the window at the size of a
// scaling it no longer has. A size the user chose is kept, scaled.

#pragma once

#include <windows.h>

#include <optional>

namespace viewport::ui {

class SizeKeeper {
public:
    /// The client area at 100% scaling. A resizable window cannot be made smaller than this.
    void start(SIZE client_dips, bool resizable) noexcept;

    [[nodiscard]] bool active() const noexcept { return m_dips.cx > 0; }

    struct Outcome {
        bool handled = false;  ///< The message is dealt with: return 0.
        bool rescaled = false; ///< The DPI changed: fonts and layout need doing again.
    };

    /// Call with every message of the window.
    [[nodiscard]] Outcome follow(HWND window, UINT message, WPARAM wparam, LPARAM lparam) noexcept;

    /// Gives the window its size for `dpi`, at `position` if given, on the screen.
    void place(HWND window, UINT dpi, std::optional<POINT> position = std::nullopt) noexcept;

private:
    void remember(HWND window) noexcept;

    SIZE m_dips{};
    SIZE m_minimum_dips{};
    bool m_resizable = false;
    UINT m_placed_dpi = 0; ///< The DPI the present size was worked out for.
    bool m_screen_changed = false;
    bool m_minimized = false;
    SIZE m_size_before_move{}; ///< To tell a move from a resize.
};

} // namespace viewport::ui

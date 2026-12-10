// Minimal base class for a top-level Win32 window owned by a C++ object.
//
// The object is attached to its HWND through GWLP_USERDATA. Exceptions never propagate into
// Windows: a message handler that throws is logged and the message falls back to the default.

#pragma once

#include <windows.h>

#include <optional>
#include <string_view>

#include "common/error.hpp"

namespace viewport::ui {

/// Logical pixels at 100% display scaling.
inline constexpr UINT k_default_dpi = USER_DEFAULT_SCREEN_DPI;

/// Converts device-independent pixels to physical pixels for `dpi`.
[[nodiscard]] int scale(int dips, UINT dpi) noexcept;

class Window {
public:
    Window() = default;
    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;
    Window(Window&&) = delete;
    Window& operator=(Window&&) = delete;

    /// Destroys the window if it still exists.
    virtual ~Window();

    [[nodiscard]] HWND handle() const noexcept { return m_window; }

protected:
    struct Creation {
        std::wstring_view class_name;
        std::wstring_view title;
        DWORD style = WS_OVERLAPPEDWINDOW;
        DWORD ex_style = 0;
        int width_dips = CW_USEDEFAULT;  ///< Client-area width at 100% scaling.
        int height_dips = CW_USEDEFAULT; ///< Client-area height at 100% scaling.
        HWND owner = nullptr;            ///< For a pop-up: the window it stays above.
    };

    /// Registers the class (once) and creates the window; on_message starts receiving messages
    /// during this call.
    [[nodiscard]] Status create_window(const Creation& creation);

    /// Handles a message; std::nullopt passes it to DefWindowProcW.
    virtual std::optional<LRESULT> on_message(UINT message, WPARAM wparam, LPARAM lparam) = 0;

    [[nodiscard]] UINT dpi() const noexcept;
    [[nodiscard]] int scale(int dips) const noexcept { return ui::scale(dips, dpi()); }

private:
    static LRESULT CALLBACK procedure(HWND window, UINT message, WPARAM wparam, LPARAM lparam);

    HWND m_window = nullptr;
};

} // namespace viewport::ui

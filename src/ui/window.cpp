#include "ui/window.hpp"

#include <windows.h>

#include <exception>
#include <optional>
#include <string>

#include "common/error.hpp"
#include "common/log.hpp"

namespace viewport::ui {

int scale(int dips, UINT dpi) noexcept {
    return MulDiv(dips, static_cast<int>(dpi), static_cast<int>(k_default_dpi));
}

Window::~Window() {
    if (m_window != nullptr) {
        // Detach first: the derived part of this object is already destroyed, so the messages
        // DestroyWindow sends must not reach on_message.
        SetWindowLongPtrW(m_window, GWLP_USERDATA, 0);
        DestroyWindow(m_window);
    }
}

UINT Window::dpi() const noexcept {
    return m_window != nullptr ? GetDpiForWindow(m_window) : GetDpiForSystem();
}

Status Window::create_window(const Creation& creation) {
    auto* const instance = GetModuleHandleW(nullptr);
    const std::wstring class_name{creation.class_name};

    WNDCLASSEXW window_class{};
    window_class.cbSize = sizeof(window_class);
    window_class.lpfnWndProc = &Window::procedure;
    window_class.hInstance = instance;
    window_class.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    // Win32 encodes system brushes as COLOR_* + 1.
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast,performance-no-int-to-ptr)
    window_class.hbrBackground = reinterpret_cast<HBRUSH>(static_cast<INT_PTR>(COLOR_WINDOW + 1));
    window_class.lpszClassName = class_name.c_str();
    // The application icon (resource 1, see cmake/version.rc.in), at the large and small sizes
    // Windows asks for, so the title bar and taskbar get crisp versions instead of a shrunk one.
    const auto icon = [instance](int width_metric, int height_metric) {
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): LoadImage's contract.
        return reinterpret_cast<HICON>(LoadImageW(
            instance,
            MAKEINTRESOURCEW(1),
            IMAGE_ICON,
            GetSystemMetrics(width_metric),
            GetSystemMetrics(height_metric),
            LR_DEFAULTCOLOR | LR_SHARED
        ));
    };
    window_class.hIcon = icon(SM_CXICON, SM_CYICON);
    window_class.hIconSm = icon(SM_CXSMICON, SM_CYSMICON);
    if (RegisterClassExW(&window_class) == 0 && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        return std::unexpected{last_win32_error("RegisterClassExW")};
    }

    // Size the frame so the client area matches the requested size at the system DPI.
    const UINT system_dpi = GetDpiForSystem();
    RECT frame{
        .left = 0,
        .top = 0,
        .right = ui::scale(creation.width_dips, system_dpi),
        .bottom = ui::scale(creation.height_dips, system_dpi),
    };
    const bool sized = creation.width_dips != CW_USEDEFAULT;
    const DWORD style =
        creation.resizable ? creation.style | WS_THICKFRAME | WS_MAXIMIZEBOX : creation.style;
    if (sized) {
        AdjustWindowRectExForDpi(&frame, style, FALSE, creation.ex_style, system_dpi);
    }
    if (sized && (creation.keeps_size || creation.resizable)) {
        m_sizing.start({.cx = creation.width_dips, .cy = creation.height_dips}, creation.resizable);
    }

    // m_window is set from WM_NCCREATE, during this call.
    const std::wstring title{creation.title};
    const bool created = CreateWindowExW(
                             creation.ex_style,
                             class_name.c_str(),
                             title.c_str(),
                             style,
                             CW_USEDEFAULT,
                             CW_USEDEFAULT,
                             sized ? frame.right - frame.left : CW_USEDEFAULT,
                             sized ? frame.bottom - frame.top : CW_USEDEFAULT,
                             creation.owner,
                             nullptr,
                             instance,
                             this
                         )
                         != nullptr;
    if (!created) {
        return std::unexpected{last_win32_error("CreateWindowExW")};
    }
    // The window may be on a screen scaled differently from the one the process started on.
    if (m_sizing.active()) {
        m_sizing.place(m_window, GetDpiForWindow(m_window));
    }
    return {};
}

LRESULT CALLBACK Window::procedure(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    if (message == WM_NCCREATE) {
        // NOLINTBEGIN(cppcoreguidelines-pro-type-reinterpret-cast,performance-no-int-to-ptr)
        const auto* creation = reinterpret_cast<const CREATESTRUCTW*>(lparam);
        auto* self = static_cast<Window*>(creation->lpCreateParams);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        // NOLINTEND(cppcoreguidelines-pro-type-reinterpret-cast,performance-no-int-to-ptr)
        self->m_window = window;
    }

    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast,performance-no-int-to-ptr)
    auto* self = reinterpret_cast<Window*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (self == nullptr) {
        return DefWindowProcW(window, message, wparam, lparam);
    }

    std::optional<LRESULT> handled;
    try {
        handled = self->on_message(message, wparam, lparam);
        if (self->m_sizing.active()) {
            const auto sizing = self->m_sizing.follow(window, message, wparam, lparam);
            if (sizing.rescaled) {
                self->on_scale_changed();
            }
            if (sizing.handled) {
                handled = 0;
            }
        }
    } catch (const std::exception& failure) {
        log::error("window message 0x{:04X} failed: {}", message, failure.what());
    }

    if (message == WM_NCDESTROY) {
        SetWindowLongPtrW(window, GWLP_USERDATA, 0);
        self->m_window = nullptr;
    }
    return handled ? *handled : DefWindowProcW(window, message, wparam, lparam);
}

} // namespace viewport::ui

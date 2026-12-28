// What makes the host window and the drop tile one application to the taskbar, so that their
// windows share one icon. They are separate programs, so each names itself before it opens a
// window.

#pragma once

#include <windows.h>

#include <shobjidl.h>

namespace viewport::host::drop {

inline constexpr const wchar_t* k_app_user_model_id = L"Viewport.Host";

/// The tile's when the laptop asks for it to have a taskbar icon of its own.
inline constexpr const wchar_t* k_send_app_user_model_id = L"Viewport.SendToPC";

/// The tile's argument, after the pipe's name, that asks for that.
inline constexpr const wchar_t* k_own_icon_argument = L"own-icon";

/// Without it the windows are only grouped apart, so a failure is not acted on.
inline void use_app_identity(const wchar_t* id = k_app_user_model_id) noexcept {
    static_cast<void>(SetCurrentProcessExplicitAppUserModelID(id));
}

} // namespace viewport::host::drop

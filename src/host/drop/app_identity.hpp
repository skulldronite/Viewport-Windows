// What makes the host window and the drop tile one application to the taskbar, so that their
// windows share one icon. They are separate programs, so each names itself before it opens a
// window.

#pragma once

#include <windows.h>

#include <shobjidl.h>

namespace viewport::host::drop {

inline constexpr const wchar_t* k_app_user_model_id = L"Viewport.Host";

/// Without it the windows are only grouped apart, so a failure is not acted on.
inline void use_app_identity() noexcept {
    static_cast<void>(SetCurrentProcessExplicitAppUserModelID(k_app_user_model_id));
}

} // namespace viewport::host::drop

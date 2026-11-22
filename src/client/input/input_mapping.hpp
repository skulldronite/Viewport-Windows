// Pure translations from Win32 window messages to protocol input events.

#pragma once

#include <windows.h>

#include <cstdint>
#include <optional>

#include "client/video/letterbox.hpp"
#include "protocol/input_events.hpp"

namespace viewport::client {

/// The key in a WM_KEYDOWN/WM_KEYUP/WM_SYSKEYDOWN/WM_SYSKEYUP message, by scan code. Returns
/// std::nullopt for other messages and for keys without a scan code (some media keys) that
/// Windows cannot map to one either.
[[nodiscard]] std::optional<protocol::KeyEvent>
key_event_from_message(UINT message, WPARAM wparam, LPARAM lparam);

/// The host position (0..65535 across the streamed screen) under `point`, a client-area point
/// of a window showing the picture at `picture`. Outside the picture: std::nullopt, unless
/// `clamp` (a drag holding a button) pins it to the nearest edge.
[[nodiscard]] std::optional<protocol::MouseMove>
pointer_position(POINT point, const PictureRect& picture, bool clamp) noexcept;

/// The button of a WM_[LRMX]BUTTON{DOWN,UP} message, or std::nullopt for other messages.
[[nodiscard]] std::optional<protocol::MouseButtonEvent>
button_event_from_message(UINT message, WPARAM wparam) noexcept;

} // namespace viewport::client

// Following the desktop that receives input.
//
// UAC prompts, the lock screen and the sign-in screen are on a separate "secure" desktop.
// Capture and injection only reach the desktop their thread is on, so those threads move with
// it. Only the SYSTEM agent may open the secure desktop; elsewhere the thread stays put.

#pragma once

namespace viewport::host {

/// Moves the calling thread to the desktop that receives input now, if it may. Returns true if
/// the thread changed desktop. The thread must own no windows or hooks.
bool follow_input_desktop() noexcept;

} // namespace viewport::host

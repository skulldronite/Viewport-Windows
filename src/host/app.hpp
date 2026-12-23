// The host application in its broker role: the window the user launches.

#pragma once

namespace viewport::host {

/// Runs the host until its window is closed; returns the process exit code. `helper_requested`
/// (development builds only, for now) does the desktop work in a separate agent process.
[[nodiscard]] int run_broker(int show_command, bool helper_requested);

} // namespace viewport::host

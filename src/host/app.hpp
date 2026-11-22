// The host application in its broker role: the window the user launches.

#pragma once

namespace viewport::host {

/// Runs the host until its window is closed; returns the process exit code.
[[nodiscard]] int run_broker(int show_command);

} // namespace viewport::host

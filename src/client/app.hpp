// The client application: the window the user opens on the laptop.

#pragma once

namespace viewport::client {

/// Runs the client until its window is closed; returns the process exit code.
[[nodiscard]] int run_client(int show_command);

} // namespace viewport::client

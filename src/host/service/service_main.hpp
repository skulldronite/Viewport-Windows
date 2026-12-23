// The host application in its service role: LocalSystem, no window, no network.
//
// It watches the window process. If that ends without stopping the service first (a crash, or
// Task Manager), it undoes what the window had changed on the PC and removes itself.

#pragma once

#include <windows.h>

#include <optional>
#include <span>
#include <string>

namespace viewport::host::service {

/// What the service is told when it is started.
struct ServiceArguments {
    DWORD window_process = 0;
    std::wstring pipe_name; ///< Where the window waits for its agent.
};

/// Reads "<window's process ID> <pipe name>"; std::nullopt for anything else.
[[nodiscard]] std::optional<ServiceArguments>
parse_service_arguments(std::span<const wchar_t* const> arguments);

/// Hands the process to the service manager until the service stops; returns the exit code.
[[nodiscard]] int run_service();

} // namespace viewport::host::service

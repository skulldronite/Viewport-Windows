// The host application in its agent role: no window and no network, only the desktop work the
// window asks for over its pipe.

#pragma once

#include <windows.h>

#include <optional>
#include <span>
#include <string>

namespace viewport::host::agent {

/// What the agent is told on its command line.
struct AgentArguments {
    std::wstring pipe_name;
    DWORD window_process = 0; ///< The pipe's server must be this process.
};

/// Reads "--agent <pipe name> <window's process ID>", the arguments after the exe's path;
/// std::nullopt for anything else.
[[nodiscard]] std::optional<AgentArguments>
parse_agent_arguments(std::span<const wchar_t* const> arguments);

/// Connects, serves until the window lets go, and returns the process exit code.
[[nodiscard]] int run_agent(const AgentArguments& arguments);

} // namespace viewport::host::agent

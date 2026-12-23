// Keeps one agent running in whichever session is on the PC's screen.

#pragma once

#include <windows.h>

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>

#include "host/service/agent_process.hpp"

namespace viewport::host::service {

class AgentKeeper {
public:
    AgentKeeper(std::filesystem::path executable, std::wstring command_line) noexcept
        : m_executable{std::move(executable)}, m_command_line{std::move(command_line)} {}

    /// Ends an agent that has died or is in the wrong session, and starts one if it is time.
    /// Returns how long the caller may wait before calling again (INFINITE: until something
    /// happens).
    [[nodiscard]] DWORD update();

    /// The running agent's process handle, or nullptr.
    [[nodiscard]] HANDLE agent() const noexcept { return m_agent ? m_agent->handle() : nullptr; }

private:
    std::filesystem::path m_executable;
    std::wstring m_command_line;
    std::optional<AgentProcess> m_agent;
    std::uint64_t m_started = 0; ///< GetTickCount64() when m_agent started.
    std::uint64_t m_delay = 0;
    std::uint64_t m_not_before = 0;
};

} // namespace viewport::host::service

// The agent as the service runs it: LocalSystem, but inside the session of whoever sits at the
// PC, where it can see that session's desktops.

#pragma once

#include <windows.h>

#include <wil/resource.h>

#include <cstdint>
#include <filesystem>
#include <string>
#include <utility>

#include "common/error.hpp"

namespace viewport::host::service {

/// What WTSGetActiveConsoleSessionId() gives while nobody's session is on the screen.
inline constexpr DWORD k_no_session = 0xFFFF'FFFF;

class AgentProcess {
public:
    /// Starts `executable` with `command_line` in `session`, with this process's own rights
    /// (which must be LocalSystem's). It ends when this object does.
    [[nodiscard]] static Result<AgentProcess>
    start(const std::filesystem::path& executable, const std::wstring& command_line, DWORD session);

    /// Signalled once the agent has ended.
    [[nodiscard]] HANDLE handle() const noexcept { return m_process.get(); }
    [[nodiscard]] DWORD session() const noexcept { return m_session; }

private:
    AgentProcess(wil::unique_handle job, wil::unique_process_handle process, DWORD session) noexcept
        : m_job{std::move(job)}, m_process{std::move(process)}, m_session{session} {}

    wil::unique_handle m_job; ///< Ends the agent when closed.
    wil::unique_process_handle m_process;
    DWORD m_session;
};

/// How long to wait before starting the next agent, in milliseconds. `previous` is the delay
/// used last time, `lived` how long that agent ran (0 if it never started): one that keeps
/// dying at once is restarted less and less often.
[[nodiscard]] std::uint64_t restart_delay(std::uint64_t previous, std::uint64_t lived) noexcept;

} // namespace viewport::host::service

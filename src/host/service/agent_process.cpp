#include "host/service/agent_process.hpp"

#include <windows.h>

#include <wil/resource.h>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <string>
#include <utility>

#include "common/error.hpp"
#include "host/ipc/process_job.hpp"

namespace viewport::host::service {

namespace {

constexpr std::uint64_t k_first_delay_ms = 500;
constexpr std::uint64_t k_longest_delay_ms = 30'000;
/// An agent that ran this long was working: its end is not part of a series of failures.
constexpr std::uint64_t k_settled_ms = 10'000;

/// A copy of this process's token that puts new processes into `session`.
[[nodiscard]] Result<wil::unique_handle> token_for_session(DWORD session) {
    wil::unique_handle own;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_DUPLICATE, &own) == FALSE) {
        return std::unexpected{last_win32_error("OpenProcessToken")};
    }
    wil::unique_handle token;
    if (DuplicateTokenEx(
            own.get(), MAXIMUM_ALLOWED, nullptr, SecurityImpersonation, TokenPrimary, &token
        )
        == FALSE) {
        return std::unexpected{last_win32_error("DuplicateTokenEx")};
    }
    if (SetTokenInformation(token.get(), TokenSessionId, &session, sizeof(session)) == FALSE) {
        return std::unexpected{last_win32_error("moving the token to the user's session")};
    }
    return token;
}

} // namespace

Result<AgentProcess> AgentProcess::start(
    const std::filesystem::path& executable, const std::wstring& command_line, DWORD session
) {
    auto token = token_for_session(session);
    if (!token) {
        return std::unexpected{std::move(token.error())};
    }
    auto job = ipc::kill_on_close_job();
    if (!job) {
        return std::unexpected{std::move(job.error())};
    }
    std::wstring desktop = LR"(winsta0\default)";
    std::wstring arguments{command_line}; // Windows may write into the one it is given
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.lpDesktop = desktop.data();
    wil::unique_process_information process;
    if (CreateProcessAsUserW(
            token->get(),
            executable.c_str(),
            arguments.data(),
            nullptr,
            nullptr,
            FALSE,
            static_cast<DWORD>(CREATE_SUSPENDED) | static_cast<DWORD>(CREATE_NO_WINDOW),
            nullptr,
            nullptr,
            &startup,
            &process
        )
        == FALSE) {
        return std::unexpected{last_win32_error("starting the agent in the user's session")};
    }
    if (AssignProcessToJobObject(job->get(), process.hProcess) == FALSE
        || ResumeThread(process.hThread) == static_cast<DWORD>(-1)) {
        const Error error = last_win32_error("preparing the agent");
        TerminateProcess(process.hProcess, 1);
        return std::unexpected{error};
    }
    wil::unique_process_handle handle{std::exchange(process.hProcess, nullptr)};
    return AgentProcess{std::move(*job), std::move(handle), session};
}

std::uint64_t restart_delay(std::uint64_t previous, std::uint64_t lived) noexcept {
    if (lived >= k_settled_ms || previous == 0) {
        return k_first_delay_ms;
    }
    return std::min(previous * 2, k_longest_delay_ms);
}

} // namespace viewport::host::service

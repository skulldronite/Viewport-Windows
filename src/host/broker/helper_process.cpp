#include "host/broker/helper_process.hpp"

#include <windows.h>

#include <wil/resource.h>

#include <filesystem>
#include <format>
#include <memory>
#include <string>
#include <utility>

#include "common/error.hpp"
#include "host/ipc/peer.hpp"
#include "host/ipc/pipe.hpp"
#include "host/ipc/remote_engine.hpp"

namespace viewport::host {

namespace {

constexpr DWORD k_exit_wait_ms = 3'000;

/// A job that ends its processes when its last handle closes.
[[nodiscard]] Result<wil::unique_handle> kill_on_close_job() {
    wil::unique_handle job{CreateJobObjectW(nullptr, nullptr)};
    if (!job) {
        return std::unexpected{last_win32_error("CreateJobObject")};
    }
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (SetInformationJobObject(
            job.get(), JobObjectExtendedLimitInformation, &limits, sizeof(limits)
        )
        == FALSE) {
        return std::unexpected{last_win32_error("SetInformationJobObject")};
    }
    return job;
}

/// Starts the agent inside `job`, so it cannot outlive the window even for an instant.
[[nodiscard]] Result<wil::unique_process_information>
start_agent(const std::filesystem::path& executable, const std::wstring& pipe_name, HANDLE job) {
    std::wstring command_line = std::format(
        LR"("{}" --agent {} {})", executable.native(), pipe_name, GetCurrentProcessId()
    );
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    wil::unique_process_information process;
    if (CreateProcessW(
            executable.c_str(),
            command_line.data(),
            nullptr,
            nullptr,
            FALSE,
            CREATE_SUSPENDED,
            nullptr,
            nullptr,
            &startup,
            &process
        )
        == FALSE) {
        return std::unexpected{last_win32_error("starting the screen capture helper")};
    }
    if (AssignProcessToJobObject(job, process.hProcess) == FALSE
        || ResumeThread(process.hThread) == static_cast<DWORD>(-1)) {
        const Error error = last_win32_error("preparing the screen capture helper");
        TerminateProcess(process.hProcess, 1);
        return std::unexpected{error};
    }
    return process;
}

} // namespace

HelperProcess::HelperProcess(
    wil::unique_handle job, wil::unique_process_handle process, ipc::RemoteEngine& engine
) noexcept
    : m_job{std::move(job)}, m_process{std::move(process)}, m_engine{engine} {}

Result<std::unique_ptr<HelperProcess>> HelperProcess::launch(
    const std::filesystem::path& executable, ipc::PipeAccess access, ipc::RemoteEngine& engine
) {
    const auto name = ipc::random_pipe_name();
    if (!name) {
        return std::unexpected{name.error()};
    }
    auto server = ipc::PipeServer::create(*name, access);
    if (!server) {
        return std::unexpected{std::move(server.error())};
    }
    auto job = kill_on_close_job();
    if (!job) {
        return std::unexpected{std::move(job.error())};
    }
    auto process = start_agent(executable, *name, job->get());
    if (!process) {
        return std::unexpected{std::move(process.error())};
    }
    // The process handle doubles as the cancel event: an agent that exits will not connect.
    auto connection = server->accept(k_start_timeout, process->hProcess);
    if (!connection) {
        return std::unexpected{std::move(connection.error())};
    }
    if (auto verified = ipc::verify_peer(
            **connection,
            ipc::PeerRole::Client,
            {.process_id = process->dwProcessId, .image = executable}
        );
        !verified) {
        return std::unexpected{std::move(verified.error())};
    }
    engine.attach(std::move(*connection));
    wil::unique_process_handle handle{std::exchange(process->hProcess, nullptr)};
    // Private constructor, so std::make_unique cannot be used.
    return std::unique_ptr<HelperProcess>{
        new HelperProcess{std::move(*job), std::move(handle), engine}
    };
}

HelperProcess::~HelperProcess() {
    m_engine.detach();
    WaitForSingleObject(m_process.get(), k_exit_wait_ms);
}

} // namespace viewport::host

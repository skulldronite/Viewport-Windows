// Runs the agent as a child of the window, with the window's own rights, and connects a
// RemoteEngine to it. For development and testing: the finished host has the temporary service
// start the agent as SYSTEM instead.

#pragma once

#include <wil/resource.h>

#include <chrono>
#include <filesystem>
#include <memory>

#include "common/error.hpp"
#include "host/ipc/pipe.hpp"
#include "host/ipc/remote_engine.hpp"

namespace viewport::host {

class HelperProcess {
public:
    /// How long the agent has to connect.
    static constexpr std::chrono::milliseconds k_start_timeout{10'000};

    /// Starts `executable` in its agent role and attaches `engine` to it once it has connected
    /// and proved to be that process. `engine` must outlive the returned object.
    [[nodiscard]] static Result<std::unique_ptr<HelperProcess>> launch(
        const std::filesystem::path& executable, ipc::PipeAccess access, ipc::RemoteEngine& engine
    );

    HelperProcess(const HelperProcess&) = delete;
    HelperProcess& operator=(const HelperProcess&) = delete;
    HelperProcess(HelperProcess&&) = delete;
    HelperProcess& operator=(HelperProcess&&) = delete;
    /// Lets go of the agent and gives it a moment to leave; then it is ended.
    ~HelperProcess();

private:
    HelperProcess(
        wil::unique_handle job, wil::unique_process_handle process, ipc::RemoteEngine& engine
    ) noexcept;

    wil::unique_handle m_job; ///< Ends the agent if the window dies.
    wil::unique_process_handle m_process;
    ipc::RemoteEngine& m_engine;
};

} // namespace viewport::host

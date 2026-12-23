// The window's end for agents it did not start itself: it waits on the pipe, checks who
// connected, hands the connection to the RemoteEngine, and waits for the next agent when that
// one goes (the service replaces it when the user at the PC changes).

#pragma once

#include <wil/resource.h>

#include <chrono>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#include <utility>

#include "common/error.hpp"
#include "host/ipc/pipe.hpp"
#include "host/ipc/remote_engine.hpp"

namespace viewport::host {

class AgentLink {
public:
    /// Creates the pipe, so it exists before any agent looks for it. `engine` must outlive the
    /// returned object.
    [[nodiscard]] static Result<std::unique_ptr<AgentLink>>
    create(const std::wstring& pipe_name, ipc::PipeAccess access, ipc::RemoteEngine& engine);

    AgentLink(const AgentLink&) = delete;
    AgentLink& operator=(const AgentLink&) = delete;
    AgentLink(AgentLink&&) = delete;
    AgentLink& operator=(AgentLink&&) = delete;
    ~AgentLink();

    /// Accepts agents from now on: only processes running `image`.
    void accept_from(std::filesystem::path image);

    /// Waits for the first agent to be attached; false if none came in time.
    [[nodiscard]] bool wait_for_agent(std::chrono::milliseconds timeout) const noexcept;

private:
    AgentLink(
        std::wstring pipe_name,
        ipc::PipeAccess access,
        ipc::PipeServer server,
        ipc::RemoteEngine& engine
    ) noexcept;

    void run(const std::stop_token& stop, const std::filesystem::path& image);
    /// Serves one agent until it is gone or this object is being destroyed.
    void serve_agent(
        const std::stop_token& stop, const std::filesystem::path& image, ipc::PipeServer& server
    );

    std::wstring m_pipe_name;
    ipc::PipeAccess m_access;
    std::unique_ptr<ipc::PipeServer> m_server; ///< The first one; the thread makes the rest.
    ipc::RemoteEngine& m_engine;
    wil::unique_event_nothrow m_stop;
    wil::unique_event_nothrow m_attached; ///< Set once the first agent is attached.
    std::jthread m_thread;
};

} // namespace viewport::host

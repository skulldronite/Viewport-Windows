// Where the desktop work happens: in the window's own process, or in an agent process. Also
// holds the temporary service for as long as the window runs.

#pragma once

#include <filesystem>
#include <memory>
#include <string>

#include "common/error.hpp"

#include "host/broker/agent_link.hpp"
#include "host/broker/helper_process.hpp"
#include "host/engine/host_engine.hpp"
#include "host/engine/local_engine.hpp"
#include "host/ipc/remote_engine.hpp"
#include "host/service/service_session.hpp"

namespace viewport::host {

struct DesktopOptions {
    std::filesystem::path executable;
    bool development = false;      ///< A development build: no service.
    bool helper_requested = false; ///< Development builds: use an agent process.
};

class Desktop {
public:
    explicit Desktop(const DesktopOptions& options);

    [[nodiscard]] HostEngine& engine() noexcept;

    /// Ctrl+Alt+Del, which only the temporary service can send.
    [[nodiscard]] Status send_secure_attention() const;

    /// What the user should be told, or empty: the temporary service could not be set up.
    [[nodiscard]] const std::string& warning() const noexcept { return m_warning; }

private:
    LocalEngine m_local;
    ipc::RemoteEngine m_remote;
    // Destroyed in reverse: the service stops before the link to its agent, and both before
    // m_remote.
    std::unique_ptr<HelperProcess> m_helper;
    std::unique_ptr<AgentLink> m_link;
    std::unique_ptr<service::ServiceSession> m_service;
    std::string m_warning;

    /// Installs the temporary service and waits for its agent.
    [[nodiscard]] Status start_service(const std::filesystem::path& executable);
};

} // namespace viewport::host

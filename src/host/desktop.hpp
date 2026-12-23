// Where the desktop work happens: in the window's own process, or in an agent process. Also
// holds the temporary service for as long as the window runs.

#pragma once

#include <filesystem>
#include <memory>
#include <string>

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

    /// What the user should be told, or empty: the temporary service could not be set up.
    [[nodiscard]] const std::string& warning() const noexcept { return m_warning; }

private:
    LocalEngine m_local;
    ipc::RemoteEngine m_remote;
    std::unique_ptr<HelperProcess> m_helper; ///< After m_remote, which it detaches when ending.
    std::unique_ptr<service::ServiceSession> m_service;
    std::string m_warning;
};

} // namespace viewport::host

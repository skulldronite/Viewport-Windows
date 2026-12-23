#include "host/desktop.hpp"

#include <memory>
#include <utility>

#include "common/error.hpp"
#include "common/log.hpp"
#include "host/broker/helper_process.hpp"
#include "host/engine/host_engine.hpp"
#include "host/ipc/pipe.hpp"
#include "host/service/service_session.hpp"

namespace viewport::host {

Desktop::Desktop(const DesktopOptions& options) {
    if (options.development) {
        if (!options.helper_requested) {
            return;
        }
        auto helper =
            HelperProcess::launch(options.executable, ipc::PipeAccess::CurrentUser, m_remote);
        if (helper) {
            m_helper = std::move(*helper);
            log::info("desktop work runs in an agent process");
        } else {
            log::error("agent process not started: {}", helper.error().describe());
        }
        return;
    }
    if (options.helper_requested) {
        log::warning("--helper is only for development builds; ignored");
    }
    const auto pipe_name = ipc::random_pipe_name();
    if (!pipe_name) {
        m_warning = pipe_name.error().describe();
        return;
    }
    auto service = service::ServiceSession::start(options.executable, *pipe_name);
    if (service) {
        m_service = std::move(*service);
    } else {
        log::error("temporary service not started: {}", service.error().describe());
        m_warning = service.error().describe();
    }
}

HostEngine& Desktop::engine() noexcept {
    if (m_helper) {
        return m_remote;
    }
    return m_local;
}

} // namespace viewport::host

#include "host/desktop.hpp"

#include <chrono>
#include <filesystem>
#include <memory>
#include <utility>

#include "common/error.hpp"
#include "common/log.hpp"
#include "host/broker/agent_link.hpp"
#include "host/broker/helper_process.hpp"
#include "host/engine/host_engine.hpp"
#include "host/ipc/pipe.hpp"
#include "host/service/service_control.hpp"
#include "host/service/service_session.hpp"

namespace viewport::host {

namespace {

/// Longest the first agent may take to appear.
constexpr std::chrono::milliseconds k_agent_wait{10'000};

} // namespace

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
    if (auto started = start_service(options.executable); !started) {
        log::error("temporary service not used: {}", started.error().describe());
        m_warning = started.error().describe();
        m_service.reset();
        m_link.reset();
    }
}

Status Desktop::start_service(const std::filesystem::path& executable) {
    const auto pipe_name = ipc::random_pipe_name();
    if (!pipe_name) {
        return std::unexpected{pipe_name.error()};
    }
    auto link = AgentLink::create(*pipe_name, ipc::PipeAccess::Administrators, m_remote);
    if (!link) {
        return std::unexpected{std::move(link.error())};
    }
    m_link = std::move(*link);
    auto service = service::ServiceSession::start(executable, *pipe_name);
    if (!service) {
        return std::unexpected{std::move(service.error())};
    }
    m_service = std::move(*service);
    m_link->accept_from(m_service->staged_executable());
    if (!m_link->wait_for_agent(k_agent_wait)) {
        return make_unexpected(ErrorKind::Timeout, "the service's screen helper did not start");
    }
    return {};
}

Status Desktop::send_secure_attention() const {
    if (!m_service) {
        return make_unexpected(ErrorKind::Unsupported, "the temporary service is not running");
    }
    return service::send_control(service::k_service_name, service::k_secure_attention_control);
}

HostEngine& Desktop::engine() noexcept {
    if (m_helper || m_link) {
        return m_remote;
    }
    return m_local;
}

} // namespace viewport::host

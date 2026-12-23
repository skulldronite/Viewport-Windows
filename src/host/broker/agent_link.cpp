#include "host/broker/agent_link.hpp"

#include <windows.h>

#include <wil/resource.h>

#include <chrono>
#include <exception>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#include <utility>

#include "common/error.hpp"
#include "common/log.hpp"
#include "host/ipc/peer.hpp"
#include "host/ipc/pipe.hpp"
#include "host/ipc/remote_engine.hpp"

namespace viewport::host {

namespace {

constexpr std::chrono::milliseconds k_look_again{200};

} // namespace

AgentLink::AgentLink(
    std::wstring pipe_name,
    ipc::PipeAccess access,
    ipc::PipeServer server,
    ipc::RemoteEngine& engine
) noexcept
    : m_pipe_name{std::move(pipe_name)},
      m_access{access},
      m_server{std::make_unique<ipc::PipeServer>(std::move(server))},
      m_engine{engine} {}

Result<std::unique_ptr<AgentLink>> AgentLink::create(
    const std::wstring& pipe_name, ipc::PipeAccess access, ipc::RemoteEngine& engine
) {
    auto server = ipc::PipeServer::create(pipe_name, access);
    if (!server) {
        return std::unexpected{std::move(server.error())};
    }
    // Private constructor, so std::make_unique cannot be used.
    std::unique_ptr<AgentLink> link{new AgentLink{pipe_name, access, std::move(*server), engine}};
    for (auto* const event : {std::addressof(link->m_stop), std::addressof(link->m_attached)}) {
        if (const HRESULT result = event->create(wil::EventOptions::ManualReset); FAILED(result)) {
            return std::unexpected{hresult_error("CreateEvent", result)};
        }
    }
    return link;
}

AgentLink::~AgentLink() {
    m_thread.request_stop();
    m_stop.SetEvent();
    if (m_thread.joinable()) {
        m_thread.join();
    }
}

void AgentLink::accept_from(std::filesystem::path image) {
    m_thread = std::jthread{[this, image = std::move(image)](const std::stop_token& stop) {
        try {
            run(stop, image);
        } catch (const std::exception& failure) {
            log::error("stopped listening for the agent: {}", failure.what());
        }
    }};
}

bool AgentLink::wait_for_agent(std::chrono::milliseconds timeout) const noexcept {
    return m_attached.wait(static_cast<DWORD>(timeout.count()));
}

void AgentLink::run(const std::stop_token& stop, const std::filesystem::path& image) {
    while (!stop.stop_requested()) {
        if (!m_server) {
            auto server = ipc::PipeServer::create(m_pipe_name, m_access);
            if (!server) {
                log::warning("agent pipe not created: {}", server.error().describe());
                m_stop.wait(static_cast<DWORD>(k_look_again.count()));
                continue;
            }
            m_server = std::make_unique<ipc::PipeServer>(std::move(*server));
        }
        serve_agent(stop, image, *m_server);
        m_server.reset(); // its pipe went with the connection
    }
}

void AgentLink::serve_agent(
    const std::stop_token& stop, const std::filesystem::path& image, ipc::PipeServer& server
) {
    auto connection = server.accept(std::chrono::milliseconds{INFINITE}, m_stop.get());
    if (!connection) {
        if (!stop.stop_requested()) {
            log::warning("no agent: {}", connection.error().describe());
        }
        return;
    }
    if (auto verified = ipc::verify_peer(
            **connection, ipc::PeerRole::Client, {.process_id = {}, .image = image}
        );
        !verified) {
        log::warning("refused an agent: {}", verified.error().describe());
        return;
    }
    m_engine.attach(std::move(*connection));
    log::info("agent connected");
    m_attached.SetEvent();
    while (!stop.stop_requested() && !m_engine.wait_until_lost(k_look_again)) {
    }
    m_engine.detach();
}

} // namespace viewport::host

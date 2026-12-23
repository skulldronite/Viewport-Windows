#include "host/service/agent_keeper.hpp"

#include <windows.h>

#include <cstdint>

#include "common/log.hpp"
#include "host/service/agent_process.hpp"

namespace viewport::host::service {

DWORD AgentKeeper::update() {
    const DWORD session = WTSGetActiveConsoleSessionId();
    const std::uint64_t now = GetTickCount64();
    if (m_agent) {
        const bool ended = WaitForSingleObject(m_agent->handle(), 0) == WAIT_OBJECT_0;
        if (ended) {
            log::warning("the agent ended");
            m_delay = restart_delay(m_delay, now - m_started);
            m_not_before = now + m_delay;
            m_agent.reset();
        } else if (m_agent->session() != session) {
            log::info("the user at the PC changed; moving the agent");
            m_agent.reset();
            m_delay = 0;
            m_not_before = now;
        } else {
            return INFINITE;
        }
    }
    if (session == k_no_session) {
        return INFINITE; // a session change will wake us
    }
    if (now < m_not_before) {
        return static_cast<DWORD>(m_not_before - now);
    }
    auto started = AgentProcess::start(m_executable, m_command_line, session);
    if (!started) {
        log::error("agent not started: {}", started.error().describe());
        m_delay = restart_delay(m_delay, 0);
        m_not_before = now + m_delay;
        return static_cast<DWORD>(m_delay);
    }
    m_agent.emplace(std::move(*started));
    m_started = now;
    log::info("agent started in session {}", session);
    return INFINITE;
}

} // namespace viewport::host::service

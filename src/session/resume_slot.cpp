#include "session/resume_slot.hpp"

#include <optional>
#include <utility>

#include "crypto/credential.hpp"
#include "crypto/secure_channel.hpp"
#include "net/endpoint.hpp"

namespace viewport::session {

void ResumeSlot::activate(crypto::Key key, const net::Endpoint& client) {
    m_key = std::move(key);
    m_client = client;
    m_state = State::Active;
}

void ResumeSlot::suspend(Clock::time_point now) noexcept {
    if (m_state == State::Active) {
        m_state = State::Waiting;
        m_deadline = now + m_grace;
    }
}

void ResumeSlot::clear() noexcept {
    m_key = crypto::Key{}; // wipes the old key
    m_state = State::Empty;
}

std::optional<crypto::Credential> ResumeSlot::resume_credential(Clock::time_point now) const {
    const bool available =
        m_state == State::Active || (m_state == State::Waiting && now < m_deadline);
    if (!available) {
        return std::nullopt;
    }
    return crypto::Credential::from_resume_key(m_key);
}

bool ResumeSlot::expire(Clock::time_point now) noexcept {
    if (m_state != State::Waiting || now < m_deadline) {
        return false;
    }
    clear();
    return true;
}

} // namespace viewport::session

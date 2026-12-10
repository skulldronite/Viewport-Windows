#include "client/session_mailbox.hpp"

#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <utility>

#include "protocol/control_messages.hpp"
#include "session/client_session.hpp"

namespace viewport::client {

session::ClientSessionEvents SessionMailbox::events(std::uint64_t generation) {
    return session::ClientSessionEvents{
        .stream_started =
            [this, generation](const protocol::StreamStarted& started) {
                deliver(generation, [&started](Mail& mail) { mail.stream_started = started; });
            },
        .disconnected =
            [this, generation](const std::string& reason, bool resumable) {
                deliver(generation, [&reason, resumable](Mail& mail) {
                    mail.status = reason;
                    mail.ended = true;
                    mail.resumable = resumable;
                });
            },
        .cursor_shape =
            [this, generation](const protocol::CursorShape& shape) {
                deliver(generation, [&shape](Mail& mail) { mail.cursor_shape = shape; });
            },
        .cursor_visibility =
            [this, generation](bool visible) {
                deliver(generation, [visible](Mail& mail) { mail.cursor_visible = visible; });
            },
    };
}

void SessionMailbox::accept_only(std::uint64_t generation) {
    const std::scoped_lock lock{m_mutex};
    m_generation = generation;
    m_mail = {};
}

SessionMailbox::Mail SessionMailbox::take() {
    const std::scoped_lock lock{m_mutex};
    return std::exchange(m_mail, {});
}

void SessionMailbox::deliver(std::uint64_t generation, const std::function<void(Mail&)>& write) {
    {
        const std::scoped_lock lock{m_mutex};
        if (generation != m_generation) {
            return; // from a session that is being thrown away
        }
        write(m_mail);
    }
    if (m_notify) {
        m_notify();
    }
}

} // namespace viewport::client

#include "client/session_mailbox.hpp"

#include <functional>
#include <mutex>
#include <string>
#include <utility>

#include "protocol/control_messages.hpp"
#include "session/client_session.hpp"

namespace viewport::client {

session::ClientSessionEvents SessionMailbox::events() {
    return session::ClientSessionEvents{
        .stream_started = [this](
                              const protocol::StreamStarted& started
                          ) { deliver([&started](Mail& mail) { mail.stream_started = started; }); },
        .disconnected =
            [this](const std::string& reason) {
                deliver([&reason](Mail& mail) {
                    mail.status = reason;
                    mail.ended = true;
                });
            },
        .cursor_shape = [this](
                            const protocol::CursorShape& shape
                        ) { deliver([&shape](Mail& mail) { mail.cursor_shape = shape; }); },
        .cursor_visibility =
            [this](bool visible) {
                deliver([visible](Mail& mail) { mail.cursor_visible = visible; });
            },
    };
}

SessionMailbox::Mail SessionMailbox::take() {
    const std::scoped_lock lock{m_mutex};
    return std::exchange(m_mail, {});
}

void SessionMailbox::clear() {
    const std::scoped_lock lock{m_mutex};
    m_mail = {};
}

void SessionMailbox::discard_status() {
    const std::scoped_lock lock{m_mutex};
    m_mail.status.reset();
}

void SessionMailbox::deliver(const std::function<void(Mail&)>& write) {
    {
        const std::scoped_lock lock{m_mutex};
        write(m_mail);
    }
    if (m_notify) {
        m_notify();
    }
}

} // namespace viewport::client

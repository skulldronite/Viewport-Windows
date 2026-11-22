// Where the session thread leaves news for the UI thread.
//
// ClientSession reports on its own thread; windows may only be touched on theirs. The mailbox
// keeps the latest of each kind of news under a lock and calls `notify` (which posts a window
// message) so the UI thread can take it all at once. Newer news of a kind replaces older: only
// the current status, stream and cursor matter.

#pragma once

#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <utility>

#include "protocol/control_messages.hpp"
#include "session/client_session.hpp"

namespace viewport::client {

class SessionMailbox {
public:
    struct Mail {
        std::optional<std::string> status;
        std::optional<protocol::StreamStarted> stream_started;
        std::optional<protocol::CursorShape> cursor_shape;
        std::optional<bool> cursor_visible;
        bool ended = false;
    };

    /// `notify` runs on the reporting thread after each delivery; keep it short.
    explicit SessionMailbox(std::function<void()> notify) : m_notify{std::move(notify)} {}

    /// Session callbacks that deliver here. The mailbox must outlive the session.
    [[nodiscard]] session::ClientSessionEvents events();

    /// Everything delivered since the last take().
    [[nodiscard]] Mail take();

    /// Forgets everything undelivered (e.g. news from a session that has ended).
    void clear();

    /// Forgets a pending status, when the UI is about to show a more specific one.
    void discard_status();

private:
    void deliver(const std::function<void(Mail&)>& write);

    std::function<void()> m_notify;
    std::mutex m_mutex;
    Mail m_mail;
};

} // namespace viewport::client

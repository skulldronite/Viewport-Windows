// Where session threads leave news for the UI thread.
//
// ClientSession reports on its own thread; windows may only be touched on theirs. The mailbox
// keeps the latest of each kind of news under a lock and calls `notify` (which posts a window
// message) so the UI thread can take it all at once. Newer news of a kind replaces older: only
// the current status, stream and cursor matter.
//
// Every session reports under a generation number. Only the current generation's news is kept,
// so a session that is being thrown away (a cancelled connect, a stale reconnect attempt) can
// never be mistaken for the current one.

#pragma once

#include <cstdint>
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
        bool resumable = false; ///< With `ended`: the connection was lost, not ended on purpose.
    };

    /// `notify` runs on the reporting thread after each delivery; keep it short.
    explicit SessionMailbox(std::function<void()> notify) : m_notify{std::move(notify)} {}

    /// Session callbacks that deliver here as `generation`. The mailbox must outlive the session.
    [[nodiscard]] session::ClientSessionEvents events(std::uint64_t generation);

    /// From now on only `generation`'s news is kept; anything undelivered is forgotten.
    void accept_only(std::uint64_t generation);

    /// Everything delivered since the last take().
    [[nodiscard]] Mail take();

private:
    void deliver(std::uint64_t generation, const std::function<void(Mail&)>& write);

    std::function<void()> m_notify;
    std::mutex m_mutex;
    std::uint64_t m_generation = 0;
    Mail m_mail;
};

} // namespace viewport::client

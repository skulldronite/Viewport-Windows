// The "Everything" clipboard: what is copied on one computer can be pasted on the other, with
// its formats and files. It crosses the network when pasted; a side with a copy-ahead folder
// (ShareOptions) fetches copied files at once.
//
// Each side runs one of these over the session's bulk connection, with three threads: the
// clipboard thread (OLE: watches local copies, puts the other side's offer on the clipboard and
// serves pastes), a reader, and a server that answers the other side's requests. The reader
// never sends or touches the clipboard, so neither side can block the other for good.

#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>

#include "clipboard/drops.hpp"

#include "common/error.hpp"
#include "session/control_channel.hpp"

namespace viewport::clipboard {

struct ShareOptions {
    /// Gives the bulk connection; runs on the clipboard thread and may block.
    std::move_only_function<Result<std::unique_ptr<session::ControlChannel>>()> connect;
    /// Whether this computer may share right now; empty means always. Any thread.
    std::function<bool()> allowed;
    /// false: only drag and drop; neither computer's clipboard is watched or touched.
    bool clipboard = true;
    DropHooks drops{};
    /// Where files copied on the other computer are fetched to before they are pasted; empty:
    /// they cross only when pasted. Its files are touched under drops.as_user.
    std::function<std::filesystem::path()> copy_ahead_root;
};

/// Thread-safe.
class ClipboardShare {
public:
    ClipboardShare();
    ClipboardShare(const ClipboardShare&) = delete;
    ClipboardShare& operator=(const ClipboardShare&) = delete;
    ClipboardShare(ClipboardShare&&) = delete;
    ClipboardShare& operator=(ClipboardShare&&) = delete;
    ~ClipboardShare();

    /// Starts sharing, replacing an earlier start(). Returns at once.
    void start(ShareOptions options);

    /// Sends what was dragged to the other computer. False, and nothing happens, before
    /// start().
    bool drop(OutgoingDrop dragged);
    /// Stops sending the drop of this ticket.
    void cancel_drop(std::uint32_t ticket);

    /// Stops: pastes in progress fail, the other computer's content leaves the clipboard.
    void stop() noexcept;

private:
    struct Worker;

    std::mutex m_mutex; ///< Guards m_worker.
    std::unique_ptr<Worker> m_worker;
};

} // namespace viewport::clipboard

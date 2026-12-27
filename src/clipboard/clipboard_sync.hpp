// Keeps this computer's clipboard and the other computer's the same during a session.
//
// Each side runs one of these. It has its own thread with a hidden window that Windows tells
// about clipboard changes, so reading, compressing and sending a large picture never holds up
// video, input or the other control messages. Only what is copied while it runs is sent. A new
// copy abandons the one still being sent, and what was just received is never sent back.

#pragma once

#include <windows.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <stop_token>
#include <thread>

#include "clipboard/clipboard_item.hpp"
#include "clipboard/clipboard_transfer.hpp"
#include "protocol/control_messages.hpp"

namespace viewport::clipboard {

/// Sends one piece to the other computer; false if it cannot be sent any more. Called on the
/// clipboard thread.
using SendChunk = std::function<bool(const protocol::ClipboardChunk&)>;

/// Thread-safe. stop() must not be called from the SendChunk function.
class ClipboardSync {
public:
    ClipboardSync();
    ClipboardSync(const ClipboardSync&) = delete;
    ClipboardSync& operator=(const ClipboardSync&) = delete;
    ClipboardSync(ClipboardSync&&) = delete;
    ClipboardSync& operator=(ClipboardSync&&) = delete;
    ~ClipboardSync();

    /// Starts sharing, replacing an earlier start(). False if the clipboard cannot be watched.
    bool start(SendChunk send);

    /// Stops sharing; returns once nothing more will be sent or written. Safe when stopped.
    void stop() noexcept;

    /// A piece from the other computer. Ignored while stopped.
    void receive(const protocol::ClipboardChunk& chunk);

private:
    struct Worker;

    std::mutex m_mutex; ///< Guards m_worker.
    std::unique_ptr<Worker> m_worker;
};

} // namespace viewport::clipboard

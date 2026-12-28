// The host's side of the shared clipboard, in whichever mode the laptop asked for.
//
// This program does it itself, as the user who started it: the SYSTEM helper never touches the
// clipboard. It is shared only while that user is the one at the PC: after switching to another
// account, the laptop sees that account's screen but not this clipboard.

#pragma once

#include <atomic>
#include <functional>
#include <memory>

#include "clipboard/clipboard_share.hpp"
#include "clipboard/clipboard_sync.hpp"
#include "protocol/control_messages.hpp"
#include "session/control_channel.hpp"

namespace viewport::host {

/// Thread-safe.
class SharedClipboard {
public:
    /// Sends a piece to the laptop; false if there is none.
    using Send = std::function<bool(const protocol::ClipboardChunk&)>;

    explicit SharedClipboard(Send send) : m_send{std::move(send)} {}

    /// The laptop asked for a stream, and for the clipboard shared this way.
    void configure(protocol::ClipboardMode mode);
    /// The laptop's connection for the "Everything" clipboard; dropped unless that was asked.
    void connected(std::unique_ptr<session::ControlChannel> channel);
    /// A piece of the laptop's copy; ignored unless sharing text and images.
    void receive(const protocol::ClipboardChunk& chunk);
    /// The session ended or lost its laptop.
    void stop() noexcept;

private:
    Send m_send;
    std::atomic<protocol::ClipboardMode> m_mode{protocol::ClipboardMode::Off};
    clipboard::ClipboardSync m_sync; ///< Destroyed before m_send, which its thread calls.
    clipboard::ClipboardShare m_share;
};

} // namespace viewport::host

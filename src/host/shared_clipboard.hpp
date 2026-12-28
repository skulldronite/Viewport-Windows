// The host's side of the shared clipboard, in whichever mode the laptop asked for.
//
// This program does it itself, as the user who started it: the SYSTEM helper never touches the
// clipboard. It is shared only while that user is the one at the PC: after switching to another
// account, the laptop sees that account's screen but not this clipboard.

#pragma once

#include <atomic>
#include <filesystem>
#include <functional>
#include <memory>
#include <span>
#include <vector>

#include "clipboard/clipboard_share.hpp"
#include "clipboard/clipboard_sync.hpp"
#include "host/drop/drop_tile.hpp"
#include "protocol/control_messages.hpp"
#include "session/control_channel.hpp"

namespace viewport::host {

/// Thread-safe.
class SharedClipboard {
public:
    /// Sends a piece to the laptop; false if there is none.
    using Send = std::function<bool(const protocol::ClipboardChunk&)>;

    explicit SharedClipboard(Send send) : m_send{std::move(send)} {}

    /// The laptop asked for a stream, and for the clipboard shared this way; with `at_once` the
    /// files it copies are fetched as soon as they are copied.
    void configure(protocol::ClipboardMode mode, bool at_once);
    /// The laptop's bulk connection: drag and drop always, and the clipboard if "Everything"
    /// was asked.
    void connected(std::unique_ptr<session::ControlChannel> channel);
    /// Copies what was dragged onto the tile to the laptop; false if there is none.
    bool drop(std::uint32_t ticket, std::vector<std::filesystem::path> files);
    void cancel_drop(std::uint32_t ticket);
    /// Has the tile told how each drop fares. Call before there is a connection; the tile must
    /// outlive the sharing, or the sharing be stopped first.
    void report_drops_to(drop::DropTile& tile);
    /// A piece of the laptop's copy; ignored unless sharing text and images.
    void receive(const protocol::ClipboardChunk& chunk);
    /// The session ended or lost its laptop.
    void stop() noexcept;

private:
    Send m_send;
    clipboard::SentReport m_report;
    std::function<void(std::uint32_t, std::span<const protocol::OfferedFile>)> m_listed;
    std::atomic<protocol::ClipboardMode> m_mode{protocol::ClipboardMode::Off};
    std::atomic<bool> m_at_once = false;
    clipboard::ClipboardSync m_sync; ///< Destroyed before m_send, which its thread calls.
    clipboard::ClipboardShare m_share;
};

} // namespace viewport::host

// What a running ClipboardShare holds. Internal to it: clipboard_share.cpp has the threads and
// the connection, share_clipboard.cpp what happens on this computer's clipboard.

#pragma once

#include <windows.h>

#include <objidl.h>
#include <wil/com.h>
#include <wil/resource.h>

#include <condition_variable>
#include <deque>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>

#include "clipboard/clipboard_share.hpp"
#include "clipboard/copy_ahead.hpp"
#include "clipboard/drops.hpp"
#include "clipboard/fetcher.hpp"
#include "clipboard/local_offer.hpp"
#include "protocol/bulk_messages.hpp"
#include "session/control_channel.hpp"

namespace viewport::clipboard {

using Channel = std::shared_ptr<session::ControlChannel>;

[[nodiscard]] inline bool
send_bulk(session::ControlChannel& channel, const protocol::BulkMessage& message) {
    return channel.send_bytes(protocol::encode_bulk_message(message)).has_value();
}

struct ClipboardShare::Worker {
    void run();
    void share(HWND window);
    void read();
    /// Acts on a received message; false if the other side is not behaving.
    [[nodiscard]] bool take(protocol::BulkMessage message);
    void serve();
    /// Sends an offer, in parts if it is large. Any thread.
    [[nodiscard]] bool
    send_offer(session::ControlChannel& link, const protocol::BulkMessage& offer);
    void announce(HWND window);
    void take_offer();
    void clear_remote() noexcept;
    /// Stops fetching the other computer's last copy; it is no longer the one to paste.
    void drop_copy_ahead() noexcept;
    [[nodiscard]] std::shared_ptr<CopyAhead>
    copy_ahead_of(const protocol::ClipboardOffer& offer, const std::shared_ptr<Fetcher>& source);
    /// Offers what waits in outgoing. The caller holds lock.
    void send_drop(std::unique_lock<std::mutex>& lock);
    /// Ends the connection and fails every paste that waits for it. Any thread.
    void disconnect() noexcept;
    /// Reports what was dragged here and not yet saved there as failed. Any thread.
    void fail_drops() noexcept;
    [[nodiscard]] bool may_share() const { return !options.allowed || options.allowed(); }

    ShareOptions options;
    wil::unique_event_nothrow stop_event;
    wil::unique_event_nothrow offer_event;
    std::mutex mutex; ///< Guards everything down to arrived.
    std::condition_variable arrived;
    std::mutex parts_mutex; ///< One large message is sent at a time.
    bool stopping = false;
    Channel channel;
    std::shared_ptr<Fetcher> fetcher;
    std::optional<protocol::ClipboardOffer> incoming;
    std::deque<protocol::ClipboardFetch> requests;
    LocalOffer local;
    std::unique_ptr<Drops> drops;
    std::deque<OutgoingDrop> outgoing;        ///< Guarded by mutex.
    std::shared_ptr<CopyAhead> ahead;         ///< Guarded by mutex.
    std::filesystem::path ahead_root;         ///< Clipboard thread only.
    wil::com_ptr_nothrow<IDataObject> remote; ///< Clipboard thread only.
    std::thread thread;
};

} // namespace viewport::clipboard

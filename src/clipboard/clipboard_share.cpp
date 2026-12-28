#include "clipboard/clipboard_share.hpp"

#include <windows.h>

#include <ole2.h>

#include <wil/resource.h>

#include <algorithm>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <exception>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

#include "clipboard/share_worker.hpp"
#include "common/log.hpp"
#include "net/tcp.hpp"
#include "protocol/bulk_messages.hpp"
#include "protocol/bulk_parts.hpp"
#include "protocol/constants.hpp"
#include "session/control_channel.hpp"

namespace viewport::clipboard {

namespace {

/// Requests waiting to be answered. The other side has at most a paste, a drop and a copy
/// ahead under way, so more than a few means it is not behaving.
constexpr std::size_t k_max_waiting_requests = 16;

} // namespace

void ClipboardShare::Worker::disconnect() noexcept {
    {
        const std::scoped_lock lock{mutex};
        if (channel) {
            channel->shutdown();
        }
        if (fetcher) {
            fetcher->close();
        }
        requests.clear();
        if (ahead) {
            ahead->cancel();
        }
        incoming = protocol::ClipboardOffer{}; // withdraw what the other side offered
    }
    arrived.notify_all();
    offer_event.SetEvent();
    fail_drops();
}

void ClipboardShare::Worker::fail_drops() noexcept try {
    std::deque<OutgoingDrop> waiting;
    {
        const std::scoped_lock lock{mutex};
        waiting.swap(outgoing);
    }
    for (const OutgoingDrop& dragged : waiting) {
        drops->sent().failed(dragged.ticket);
    }
    drops->sent().fail_all();
} catch (const std::exception& failure) {
    log::warning("drops not reported as failed: {}", failure.what()); // e.g. out of memory
}

void ClipboardShare::Worker::run() try {
    const auto ole = wil::scope_exit([] { OleUninitialize(); });
    if (FAILED(OleInitialize(nullptr))) {
        return;
    }
    auto connected = options.connect();
    if (!connected) {
        log::warning("clipboard connection failed: {}", connected.error().describe());
        return;
    }
    // A message-only window of a system class, to be told about clipboard changes.
    const wil::unique_hwnd window{CreateWindowExW(
        0, L"STATIC", nullptr, 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr
    )};
    if (!window || (options.clipboard && AddClipboardFormatListener(window.get()) == FALSE)) {
        log::warning("the clipboard cannot be watched; it is not shared");
        return;
    }
    {
        const std::scoped_lock lock{mutex};
        if (stopping) {
            return;
        }
        channel = std::move(*connected);
        fetcher =
            std::make_shared<Fetcher>([link = channel](const protocol::ClipboardFetch& fetch) {
                return send_bulk(*link, fetch);
            });
    }
    drops->start(fetcher, [link = channel](const protocol::DropEnded& ended) {
        if (!send_bulk(*link, ended)) {
            log::debug("the end of a drop not sent");
        }
    });
    if (options.copy_ahead_root) {
        const auto user = options.drops.as_user ? options.drops.as_user() : nullptr;
        if (user || !options.drops.as_user) {
            ahead_root = options.copy_ahead_root();
            CopyAhead::remove_stale(ahead_root); // left by a crash
        }
    }
    std::thread reader{&Worker::read, this};
    std::thread server{&Worker::serve, this};
    const auto join = wil::scope_exit([this, &reader, &server] {
        {
            const std::scoped_lock lock{mutex};
            stopping = true;
        }
        disconnect();
        reader.join();
        server.join();
        drops->stop();
        clear_remote();
    });
    share(window.get());
    RemoveClipboardFormatListener(window.get());
} catch (const std::exception& failure) {
    log::warning("clipboard sharing ended: {}", failure.what()); // e.g. out of memory
}

void ClipboardShare::Worker::share(HWND window) {
    const std::array events{stop_event.get(), offer_event.get()};
    while (true) {
        const DWORD woken = MsgWaitForMultipleObjects(
            static_cast<DWORD>(events.size()), events.data(), FALSE, INFINITE, QS_ALLINPUT
        );
        if (woken == WAIT_OBJECT_0 || woken == WAIT_FAILED) {
            return;
        }
        if (woken == WAIT_OBJECT_0 + 1) {
            take_offer();
        }
        MSG message{};
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE) != FALSE) {
            if (message.message == WM_CLIPBOARDUPDATE) {
                announce(window);
            } else {
                DispatchMessageW(&message); // pastes arrive as COM calls here
            }
        }
    }
}

bool ClipboardShare::Worker::send_offer(
    session::ControlChannel& link, const protocol::BulkMessage& offer
) {
    const auto frames = protocol::split_bulk_message(protocol::encode_bulk_message(offer));
    const std::scoped_lock lock{parts_mutex};
    return std::ranges::all_of(frames, [&link](const std::vector<std::byte>& frame) {
        return link.send_bytes(frame).has_value();
    });
}

void ClipboardShare::Worker::read() try {
    protocol::BulkAssembler parts;
    while (true) {
        session::ControlChannel* link = nullptr;
        {
            const std::scoped_lock lock{mutex};
            if (stopping) {
                return;
            }
            link = channel.get();
        }
        auto frame = link->receive_bytes(net::k_poll_slice, protocol::k_max_stream_message_size);
        if (!frame) {
            break;
        }
        if (!*frame) {
            continue;
        }
        auto whole = parts.take(std::move(**frame));
        if (!whole) {
            log::warning("clipboard: {}", whole.error().describe());
            break;
        }
        if (!*whole) {
            continue; // more parts to come
        }
        auto message = protocol::decode_bulk_message(**whole);
        if (!message) {
            log::warning("clipboard: {}", message.error().describe());
            break;
        }
        if (!take(std::move(*message))) {
            break;
        }
    }
    disconnect();
} catch (const std::exception& failure) {
    log::warning("clipboard reader ended: {}", failure.what());
    disconnect();
}

bool ClipboardShare::Worker::take(protocol::BulkMessage message) {
    if (auto* const data = std::get_if<protocol::ClipboardData>(&message)) {
        fetcher->deliver(std::move(*data)); // set before the reading thread started
        return true;
    }
    if (const auto* const ended = std::get_if<protocol::DropEnded>(&message)) {
        drops->sent().ended(ended->offer, ended->outcome);
        return true;
    }
    const std::scoped_lock lock{mutex};
    if (auto* const dropped = std::get_if<protocol::DropOffer>(&message)) {
        if (may_share()) {
            drops->receive(std::move(*dropped));
        }
    } else if (auto* const offer = std::get_if<protocol::ClipboardOffer>(&message)) {
        if (ahead) {
            ahead->cancel(); // at once: what it fetches is no longer wanted
        }
        incoming = std::move(*offer);
        offer_event.SetEvent();
    } else if (requests.size() < k_max_waiting_requests) {
        requests.push_back(std::get<protocol::ClipboardFetch>(message));
        arrived.notify_all();
    } else {
        return false;
    }
    return true;
}

void ClipboardShare::Worker::serve() try {
    while (true) {
        protocol::ClipboardFetch fetch;
        Channel link;
        {
            std::unique_lock lock{mutex};
            arrived.wait(lock, [this] {
                return stopping || !requests.empty() || !outgoing.empty();
            });
            if (stopping) {
                return;
            }
            if (requests.empty()) {
                send_drop(lock);
                continue;
            }
            fetch = requests.front();
            requests.pop_front();
            link = channel;
        }
        protocol::ClipboardData answer{
            .request = fetch.request,
            .status = protocol::FetchStatus::Gone,
            .total = 0,
            .bytes = {},
        };
        if (may_share()) {
            answer = (fetch.offer & protocol::k_drop_offer_bit) != 0 ? drops->answer(fetch)
                                                                     : local.answer(fetch);
        }
        if (!send_bulk(*link, std::move(answer))) {
            log::debug("clipboard data not sent");
        }
    }
} catch (const std::exception& failure) {
    log::warning("clipboard server ended: {}", failure.what());
    disconnect();
}

void ClipboardShare::Worker::send_drop(std::unique_lock<std::mutex>& lock) {
    const OutgoingDrop dropped = std::move(outgoing.front());
    outgoing.pop_front();
    const Channel link = channel;
    lock.unlock(); // listing folders can take a while
    if (!link || !may_share()) {
        drops->sent().failed(dropped.ticket);
    } else if (auto offer = drops->offer(dropped); offer && !send_offer(*link, std::move(*offer))) {
        log::debug("dropped files not offered");
        drops->sent().failed(dropped.ticket);
    }
}

ClipboardShare::ClipboardShare() = default;

ClipboardShare::~ClipboardShare() {
    stop();
}

void ClipboardShare::start(ShareOptions options) {
    stop();
    auto worker = std::make_unique<Worker>();
    worker->options = std::move(options);
    worker->drops = std::make_unique<Drops>(worker->options.drops);
    if (FAILED(worker->stop_event.create()) || FAILED(worker->offer_event.create())) {
        log::warning("clipboard sharing could not start");
        return;
    }
    worker->thread = std::thread{&Worker::run, worker.get()};
    const std::scoped_lock lock{m_mutex};
    m_worker = std::move(worker);
}

bool ClipboardShare::drop(OutgoingDrop dragged) {
    const std::scoped_lock lock{m_mutex};
    if (!m_worker || dragged.files.empty()) {
        return false;
    }
    {
        const std::scoped_lock inner{m_worker->mutex};
        m_worker->outgoing.push_back(std::move(dragged));
    }
    m_worker->arrived.notify_all();
    return true;
}

void ClipboardShare::cancel_drop(std::uint32_t ticket) {
    const std::scoped_lock lock{m_mutex};
    if (!m_worker || ticket == 0) {
        return;
    }
    {
        const std::scoped_lock inner{m_worker->mutex};
        std::erase_if(m_worker->outgoing, [ticket](const OutgoingDrop& waiting) {
            return waiting.ticket == ticket;
        });
    }
    m_worker->drops->sent().cancel(ticket);
}

void ClipboardShare::stop() noexcept {
    std::unique_ptr<Worker> worker;
    {
        const std::scoped_lock lock{m_mutex};
        worker = std::move(m_worker);
    }
    if (!worker) {
        return;
    }
    {
        const std::scoped_lock lock{worker->mutex};
        worker->stopping = true;
    }
    worker->disconnect(); // unblocks a paste that the clipboard thread is serving
    worker->stop_event.SetEvent();
    worker->thread.join();
}

} // namespace viewport::clipboard

#include "clipboard/clipboard_share.hpp"

#include <windows.h>

#include <ole2.h>

#include <wil/com.h>
#include <wil/resource.h>

#include <array>
#include <atomic>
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

#include "clipboard/drops.hpp"
#include "clipboard/fetcher.hpp"
#include "clipboard/local_offer.hpp"
#include "clipboard/remote_data.hpp"
#include "common/log.hpp"
#include "net/tcp.hpp"
#include "protocol/bulk_messages.hpp"
#include "session/control_channel.hpp"

namespace viewport::clipboard {

namespace {

/// Requests waiting to be answered. This side only ever has one outstanding, so more than a
/// few means the other computer is not behaving.
constexpr std::size_t k_max_waiting_requests = 16;
constexpr int k_set_attempts = 20;
constexpr DWORD k_set_retry_ms = 10;

using Channel = std::shared_ptr<session::ControlChannel>;

[[nodiscard]] bool send(session::ControlChannel& channel, const protocol::BulkMessage& message) {
    return channel.send_bytes(protocol::encode_bulk_message(message)).has_value();
}

} // namespace

struct ClipboardShare::Worker {
    void run();
    void share(HWND window);
    void read();
    void serve();
    void announce(HWND window);
    void take_offer();
    void clear_remote() noexcept;
    /// Offers what waits in outgoing. The caller holds lock.
    void send_drop(std::unique_lock<std::mutex>& lock);
    /// Ends the connection and fails every paste that waits for it. Any thread.
    void disconnect() noexcept;
    [[nodiscard]] bool may_share() const { return !options.allowed || options.allowed(); }

    ShareOptions options;
    wil::unique_event_nothrow stop_event;
    wil::unique_event_nothrow offer_event;
    std::mutex mutex; ///< Guards everything down to arrived.
    std::condition_variable arrived;
    bool stopping = false;
    Channel channel;
    std::shared_ptr<Fetcher> fetcher;
    std::optional<protocol::ClipboardOffer> incoming;
    std::deque<protocol::ClipboardFetch> requests;
    LocalOffer local;
    std::unique_ptr<Drops> drops;
    std::deque<OutgoingDrop> outgoing;        ///< Guarded by mutex.
    wil::com_ptr_nothrow<IDataObject> remote; ///< Clipboard thread only.
    std::thread thread;
};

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
        incoming = protocol::ClipboardOffer{}; // withdraw what the other side offered
    }
    arrived.notify_all();
    offer_event.SetEvent();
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
                return send(*link, fetch);
            });
    }
    drops->start(fetcher);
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

void ClipboardShare::Worker::announce(HWND window) {
    if (remote && OleIsCurrentClipboard(remote.get()) == S_OK) {
        return; // the other computer's content, which we put there
    }
    if (!may_share()) {
        local.withdraw();
        return;
    }
    const auto offer = local.capture(window);
    Channel link;
    {
        const std::scoped_lock lock{mutex};
        link = channel;
    }
    if (offer && link && !send(*link, *offer)) {
        log::debug("clipboard offer not sent");
    }
}

void ClipboardShare::Worker::clear_remote() noexcept {
    if (remote && OleIsCurrentClipboard(remote.get()) == S_OK) {
        OleSetClipboard(nullptr);
    }
    remote.reset();
}

void ClipboardShare::Worker::take_offer() {
    std::optional<protocol::ClipboardOffer> offer;
    std::shared_ptr<Fetcher> source;
    {
        const std::scoped_lock lock{mutex};
        offer = std::exchange(incoming, std::nullopt);
        source = fetcher;
    }
    if (!offer || !options.clipboard || !may_share()) {
        return;
    }
    auto data = make_remote_data(std::move(*offer), std::move(source));
    if (!data) {
        clear_remote(); // the other computer withdrew its offer
        return;
    }
    for (int attempt = 0; attempt < k_set_attempts; ++attempt) {
        if (SUCCEEDED(OleSetClipboard(data.get()))) {
            remote = std::move(data);
            local.withdraw(); // this computer's earlier copy is no longer on its clipboard
            return;
        }
        Sleep(k_set_retry_ms);
    }
    log::warning("the clipboard is busy; the other computer's copy was not taken");
}

void ClipboardShare::Worker::read() try {
    while (true) {
        session::ControlChannel* link = nullptr;
        {
            const std::scoped_lock lock{mutex};
            if (stopping) {
                return;
            }
            link = channel.get();
        }
        auto frame = link->receive_bytes(net::k_poll_slice, protocol::k_max_bulk_message_size);
        if (!frame) {
            break;
        }
        if (!*frame) {
            continue;
        }
        auto message = protocol::decode_bulk_message(**frame);
        if (!message) {
            log::warning("clipboard: {}", message.error().describe());
            break;
        }
        if (auto* const data = std::get_if<protocol::ClipboardData>(&*message)) {
            fetcher->deliver(std::move(*data)); // set before this thread started
            continue;
        }
        const std::scoped_lock lock{mutex};
        if (auto* const dropped = std::get_if<protocol::DropOffer>(&*message)) {
            if (may_share()) {
                drops->receive(std::move(*dropped));
            }
        } else if (auto* const offer = std::get_if<protocol::ClipboardOffer>(&*message)) {
            incoming = std::move(*offer);
            offer_event.SetEvent();
        } else if (requests.size() < k_max_waiting_requests) {
            requests.push_back(std::get<protocol::ClipboardFetch>(*message));
            arrived.notify_all();
        } else {
            break;
        }
    }
    disconnect();
} catch (const std::exception& failure) {
    log::warning("clipboard reader ended: {}", failure.what());
    disconnect();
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
        if (!send(*link, std::move(answer))) {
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
    if (link && may_share()) {
        if (auto offer = drops->offer(dropped); offer && !send(*link, std::move(*offer))) {
            log::debug("dropped files not offered");
        }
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

void ClipboardShare::drop(
    std::vector<std::filesystem::path> files, std::uint16_t x, std::uint16_t y
) {
    const std::scoped_lock lock{m_mutex};
    if (!m_worker || files.empty()) {
        return;
    }
    {
        const std::scoped_lock inner{m_worker->mutex};
        m_worker->outgoing.push_back({.files = std::move(files), .x = x, .y = y});
    }
    m_worker->arrived.notify_all();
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

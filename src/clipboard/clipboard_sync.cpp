#include "clipboard/clipboard_sync.hpp"

#include <windows.h>

#include <wil/resource.h>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <future>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>

#include "clipboard/clipboard_item.hpp"
#include "clipboard/clipboard_transfer.hpp"
#include "clipboard/system_clipboard.hpp"
#include "common/log.hpp"
#include "protocol/control_messages.hpp"

namespace viewport::clipboard {

namespace {

constexpr UINT k_incoming = WM_APP + 1;
constexpr UINT k_stop = WM_APP + 2;
/// Between two pieces, so that other control messages and the video get their turn: with 32 KiB
/// pieces this is at most 8 MiB a second.
constexpr std::chrono::milliseconds k_chunk_pause{4};

} // namespace

struct ClipboardSync::Worker {
    explicit Worker(SendChunk sender) : send{std::move(sender)} {}

    void run(std::promise<HWND> ready);
    void write_incoming(HWND owner);
    void send_change(HWND owner);

    SendChunk send;
    std::mutex mutex; ///< Guards assembler and incoming.
    ClipboardAssembler assembler;
    std::optional<PackedItem> incoming;
    std::atomic<bool> stopping{false};
    // Clipboard thread only.
    std::optional<ClipboardItem> received; ///< The last item written, so it is not sent back.
    DWORD sent_sequence = 0;
    std::uint32_t transfer = 0;
    HWND window = nullptr; ///< Set before start() returns, then constant.
    std::thread thread;
};

void ClipboardSync::Worker::run(std::promise<HWND> ready) {
    // A message-only window of a system class: it owns the clipboard when we write to it.
    const wil::unique_hwnd owner{CreateWindowExW(
        0, L"STATIC", nullptr, 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr
    )};
    if (!owner || AddClipboardFormatListener(owner.get()) == FALSE) {
        ready.set_value(nullptr);
        return;
    }
    ready.set_value(owner.get());

    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0 && message.message != k_stop) {
        try {
            if (message.message == WM_CLIPBOARDUPDATE) {
                send_change(owner.get());
            } else if (message.message == k_incoming) {
                write_incoming(owner.get());
            } else {
                DispatchMessageW(&message);
            }
        } catch (const std::exception& failure) {
            log::warning("clipboard not shared: {}", failure.what()); // e.g. out of memory
        }
    }
    RemoveClipboardFormatListener(owner.get());
}

void ClipboardSync::Worker::write_incoming(HWND owner) {
    std::optional<PackedItem> packed;
    {
        const std::scoped_lock lock{mutex};
        packed = std::exchange(incoming, std::nullopt);
    }
    if (!packed) {
        return;
    }
    auto item = unpack(*packed);
    if (item && write_clipboard(owner, *item)) {
        received = std::move(item);
    }
}

void ClipboardSync::Worker::send_change(HWND owner) {
    const DWORD sequence = GetClipboardSequenceNumber();
    if (GetClipboardOwner() == owner || sequence == sent_sequence) {
        return; // our own write, or one change announced twice
    }
    const auto item = read_clipboard(owner);
    // Clipboard tools may put what we wrote back under their own name.
    if (!item || item == received) {
        return;
    }
    const auto packed = pack(*item);
    if (!packed) {
        return;
    }
    received.reset();
    sent_sequence = sequence;
    ++transfer;
    for (std::size_t offset = 0; offset < packed->packed.size();) {
        if (stopping.load() || GetClipboardSequenceNumber() != sequence) {
            return; // replaced meanwhile: the change that replaced it is on its way here
        }
        const auto chunk = make_chunk(*packed, transfer, offset);
        if (!send(chunk)) {
            return;
        }
        offset += chunk.data.size();
        if (offset < packed->packed.size()) {
            std::this_thread::sleep_for(k_chunk_pause);
        }
    }
}

ClipboardSync::ClipboardSync() = default;

ClipboardSync::~ClipboardSync() {
    stop();
}

bool ClipboardSync::start(SendChunk send) {
    stop();
    auto worker = std::make_unique<Worker>(std::move(send));
    std::promise<HWND> ready;
    auto window = ready.get_future();
    worker->thread = std::thread{&Worker::run, worker.get(), std::move(ready)};
    worker->window = window.get();
    if (worker->window == nullptr) {
        worker->thread.join();
        log::warning("the clipboard cannot be watched; it is not shared");
        return false;
    }
    const std::scoped_lock lock{m_mutex};
    m_worker = std::move(worker);
    return true;
}

void ClipboardSync::stop() noexcept {
    std::unique_ptr<Worker> worker;
    {
        const std::scoped_lock lock{m_mutex};
        worker = std::move(m_worker);
    }
    if (!worker) {
        return;
    }
    worker->stopping.store(true);
    PostMessageW(worker->window, k_stop, 0, 0);
    worker->thread.join();
}

void ClipboardSync::receive(const protocol::ClipboardChunk& chunk) {
    const std::scoped_lock lock{m_mutex};
    if (!m_worker) {
        return;
    }
    const std::scoped_lock item_lock{m_worker->mutex};
    if (auto complete = m_worker->assembler.add(chunk)) {
        m_worker->incoming = std::move(complete);
        PostMessageW(m_worker->window, k_incoming, 0, 0);
    }
}

} // namespace viewport::clipboard

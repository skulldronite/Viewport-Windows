#include <windows.h>

#include <ole2.h>

#include <array>
#include <memory>
#include <mutex>
#include <optional>
#include <utility>

#include "clipboard/copy_ahead.hpp"
#include "clipboard/remote_data.hpp"
#include "clipboard/share_worker.hpp"
#include "common/log.hpp"
#include "protocol/bulk_messages.hpp"

namespace viewport::clipboard {

namespace {

constexpr int k_set_attempts = 20;
constexpr DWORD k_set_retry_ms = 10;

} // namespace

void ClipboardShare::Worker::announce(HWND window) {
    if (remote && OleIsCurrentClipboard(remote.get()) == S_OK) {
        return; // the other computer's content, which we put there
    }
    drop_copy_ahead(); // something else was copied here, or the clipboard was cleared
    remote.reset();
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
    if (offer && link && !send_offer(*link, *offer)) {
        log::debug("clipboard offer not sent");
    }
}

void ClipboardShare::Worker::clear_remote() noexcept {
    if (remote && OleIsCurrentClipboard(remote.get()) == S_OK) {
        OleSetClipboard(nullptr);
    }
    remote.reset();
    drop_copy_ahead();
}

void ClipboardShare::Worker::drop_copy_ahead() noexcept {
    std::shared_ptr<CopyAhead> old;
    {
        const std::scoped_lock lock{mutex};
        old = std::move(ahead);
    }
    if (old) {
        old->cancel();
    } // removed here, or when the last paste from it ends
}

std::shared_ptr<CopyAhead> ClipboardShare::Worker::copy_ahead_of(
    const protocol::ClipboardOffer& offer, const std::shared_ptr<Fetcher>& source
) {
    if (ahead_root.empty() || offer.files.empty()) {
        return nullptr;
    }
    return CopyAhead::start(
        ahead_root,
        offer,
        {
            .fetch =
                [source](const protocol::ClipboardFetch& fetch) { return source->fetch(fetch); },
            .as_user = options.drops.as_user,
        }
    );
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
    drop_copy_ahead();
    auto next = copy_ahead_of(*offer, source);
    {
        const std::scoped_lock lock{mutex};
        ahead = next;
    }
    auto data = make_remote_data(std::move(*offer), std::move(source), std::move(next));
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

} // namespace viewport::clipboard

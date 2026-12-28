#include "clipboard/drops.hpp"

#include <windows.h>

#include <shlobj.h>

#include <wil/com.h>
#include <wil/resource.h>

#include <algorithm>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <memory>
#include <mutex>
#include <numeric>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "clipboard/fetcher.hpp"
#include "clipboard/file_receiver.hpp"
#include "clipboard/local_offer.hpp"
#include "common/log.hpp"
#include "protocol/bulk_messages.hpp"

namespace viewport::clipboard {

namespace {

/// Drops waiting to be saved: more means the other computer is not behaving.
constexpr std::size_t k_max_drops = 8;

/// The shell's progress window; without one the transfer just runs.
class ProgressWindow {
public:
    explicit ProgressWindow(bool wanted) {
        if (!wanted
            || FAILED(CoCreateInstance(
                CLSID_ProgressDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&m_dialog)
            ))) {
            return;
        }
        m_dialog->SetTitle(L"Viewport: copying dropped files");
        if (FAILED(m_dialog->StartProgressDialog(nullptr, nullptr, PROGDLG_AUTOTIME, nullptr))) {
            m_dialog.reset();
        }
    }
    ProgressWindow(const ProgressWindow&) = delete;
    ProgressWindow& operator=(const ProgressWindow&) = delete;
    ProgressWindow(ProgressWindow&&) = delete;
    ProgressWindow& operator=(ProgressWindow&&) = delete;
    ~ProgressWindow() {
        if (m_dialog) {
            m_dialog->StopProgressDialog();
        }
    }

    /// false once Cancel was pressed.
    [[nodiscard]] bool update(std::uint64_t done, std::uint64_t total, std::wstring_view name) {
        if (!m_dialog) {
            return true;
        }
        const std::wstring line{name};
        m_dialog->SetLine(1, line.c_str(), TRUE, nullptr);
        m_dialog->SetProgress64(done, std::max<std::uint64_t>(total, 1));
        return m_dialog->HasUserCancelled() == FALSE;
    }

private:
    wil::com_ptr_nothrow<IProgressDialog> m_dialog;
};

/// Tells the user that a drop did not arrive; a cancelled one needs no message.
void report_failure() noexcept {
    MessageBoxW(
        nullptr,
        L"The dropped files could not be copied. Nothing of them was kept.",
        L"Viewport",
        MB_OK | MB_ICONWARNING | MB_SETFOREGROUND
    );
}

[[nodiscard]] protocol::DropOutcome outcome_of(SaveResult result) noexcept {
    switch (result) {
        case SaveResult::Saved:
            return protocol::DropOutcome::Saved;
        case SaveResult::Cancelled:
            return protocol::DropOutcome::Cancelled;
        case SaveResult::Failed:
            break;
    }
    return protocol::DropOutcome::Failed;
}

} // namespace

void Drops::start(std::shared_ptr<Fetcher> fetcher, Tell tell) {
    m_fetcher = std::move(fetcher);
    m_tell = std::move(tell);
    m_thread = std::thread{&Drops::run, this};
}

void Drops::stop() noexcept {
    {
        const std::scoped_lock lock{m_mutex};
        m_stopping = true;
    }
    m_arrived.notify_all();
    if (m_thread.joinable()) {
        m_thread.join();
    }
}

std::optional<std::shared_ptr<void>> Drops::act_as_user() const {
    if (!m_hooks.as_user) {
        return std::shared_ptr<void>{};
    }
    auto user = m_hooks.as_user();
    if (!user) {
        return std::nullopt;
    }
    return user;
}

std::optional<protocol::DropOffer> Drops::offer(const OutgoingDrop& drop) {
    const auto user = act_as_user();
    if (!user) {
        return std::nullopt;
    }
    auto local = std::make_shared<LocalOffer>();
    std::uint32_t id = 0;
    {
        const std::scoped_lock lock{m_mutex};
        id = ++m_last_id | protocol::k_drop_offer_bit;
    }
    auto offered = local->offer_files(drop.files, id);
    if (!offered) {
        m_sent.failed(drop.ticket);
        return std::nullopt;
    }
    if (m_hooks.listed && drop.ticket != 0) {
        m_hooks.listed(drop.ticket, offered->files);
    }
    const std::uint64_t total = std::accumulate(
        offered->files.begin(),
        offered->files.end(),
        std::uint64_t{0},
        [](std::uint64_t sum, const protocol::OfferedFile& file) { return sum + file.size; }
    );
    if (!m_sent.add(id, drop.ticket, std::move(local), total)) {
        return std::nullopt; // cancelled while the folders were listed
    }
    return protocol::DropOffer{.x = drop.x, .y = drop.y, .offer = std::move(*offered)};
}

protocol::ClipboardData Drops::answer(const protocol::ClipboardFetch& fetch) {
    bool cancelled = false;
    const std::shared_ptr<LocalOffer> local = m_sent.find(fetch.offer, cancelled);
    const auto user = local && !cancelled ? act_as_user() : std::nullopt;
    if (!user) {
        return {
            .request = fetch.request,
            .status = cancelled ? protocol::FetchStatus::Cancelled : protocol::FetchStatus::Gone,
            .total = 0,
            .bytes = {},
        };
    }
    protocol::ClipboardData data = local->answer(fetch);
    if (data.status == protocol::FetchStatus::Ok) {
        m_sent.served(fetch.offer, data.bytes.size());
    }
    return data;
}

void Drops::receive(protocol::DropOffer drop) {
    {
        const std::scoped_lock lock{m_mutex};
        if (m_incoming.size() >= k_max_drops) {
            return;
        }
        m_incoming.push_back(std::move(drop));
    }
    m_arrived.notify_all();
}

void Drops::save(const protocol::DropOffer& drop) {
    const auto user = m_hooks.destination ? act_as_user() : std::nullopt;
    const std::filesystem::path folder =
        user ? m_hooks.destination(drop.x, drop.y) : std::filesystem::path{};
    if (folder.empty()) {
        m_tell({.offer = drop.offer.id, .outcome = protocol::DropOutcome::Failed});
        return;
    }
    bool cancelled = false;
    SaveResult result = SaveResult::Failed;
    {
        ProgressWindow window{m_hooks.show_progress};
        result = save_files(
            drop.offer.files,
            folder,
            [this, &drop](std::uint32_t index, std::uint64_t offset, std::uint32_t length) {
                return m_fetcher->fetch({
                    .request = 0,
                    .offer = drop.offer.id,
                    .kind = protocol::FetchKind::File,
                    .index = index,
                    .offset = offset,
                    .length = length,
                });
            },
            [this,
             &window,
             &cancelled](std::uint64_t done, std::uint64_t total, std::wstring_view name) {
                const std::scoped_lock lock{m_mutex};
                if (m_stopping) {
                    cancelled = true;
                    return SaveStep::Abandon;
                }
                cancelled = !window.update(done, total, name);
                return cancelled ? SaveStep::Cancel : SaveStep::Continue;
            }
        );
    }
    SHChangeNotify(SHCNE_UPDATEDIR, SHCNF_PATHW, folder.c_str(), nullptr);
    bool stopping = false;
    {
        const std::scoped_lock lock{m_mutex};
        stopping = m_stopping;
    }
    if (stopping) {
        return;
    }
    m_tell({.offer = drop.offer.id, .outcome = outcome_of(result)});
    if (result == SaveResult::Failed && m_hooks.show_progress) {
        report_failure();
    }
}

void Drops::run() try {
    const bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED));
    const auto uninitialize = wil::scope_exit([com] {
        if (com) {
            CoUninitialize();
        }
    });
    while (true) {
        protocol::DropOffer drop;
        {
            std::unique_lock lock{m_mutex};
            m_arrived.wait(lock, [this] { return m_stopping || !m_incoming.empty(); });
            if (m_stopping) {
                return;
            }
            drop = std::move(m_incoming.front());
            m_incoming.pop_front();
        }
        save(drop);
    }
} catch (const std::exception& failure) {
    log::warning("saving dropped files ended: {}", failure.what());
}

} // namespace viewport::clipboard

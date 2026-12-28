// Drag and drop over the bulk connection: offers what was dragged here, and saves what the
// other computer dropped, with a progress window that can cancel.

#pragma once

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <thread>
#include <utility>
#include <vector>

#include "clipboard/fetcher.hpp"
#include "clipboard/local_offer.hpp"
#include "clipboard/sent_drops.hpp"
#include "protocol/bulk_messages.hpp"

namespace viewport::clipboard {

struct DropHooks {
    /// The folder to save into what was dropped at this point (MouseMove coordinates); empty
    /// refuses the drop.
    std::function<std::filesystem::path(std::uint16_t x, std::uint16_t y)> destination;
    /// Held while this thread touches files, so it does so as the user at the screen; may be
    /// empty. A null result means that is not possible, and nothing is touched.
    std::function<std::shared_ptr<void>()> as_user;
    /// Whether a progress window is shown (tests switch it off).
    bool show_progress = true;
    /// Told how what was dragged here fares on the other computer; may be empty.
    SentReport report;
    /// Told what a drop with a ticket consists of, before it is offered; may be empty.
    std::function<void(std::uint32_t ticket, std::span<const protocol::OfferedFile>)> listed;
};

/// Something dragged here, to be sent to the other computer.
struct OutgoingDrop {
    std::vector<std::filesystem::path> files;
    std::uint16_t x = 0;
    std::uint16_t y = 0;
    std::uint32_t ticket = 0; ///< To report it by; 0: nobody is waiting to hear.
};

/// Thread-safe.
class Drops {
public:
    /// Tells the other computer something about its drop.
    using Tell = std::function<void(const protocol::DropEnded&)>;

    explicit Drops(DropHooks hooks) : m_hooks{std::move(hooks)}, m_sent{m_hooks.report} {}
    Drops(const Drops&) = delete;
    Drops& operator=(const Drops&) = delete;
    Drops(Drops&&) = delete;
    Drops& operator=(Drops&&) = delete;
    ~Drops() { stop(); }

    /// Saving pieces come from `fetcher`.
    void start(std::shared_ptr<Fetcher> fetcher, Tell tell);
    /// The drops offered from here.
    [[nodiscard]] SentDrops& sent() noexcept { return m_sent; }
    /// Cancels a transfer under way. The fetcher must have been closed.
    void stop() noexcept;

    /// The message offering what was dragged; std::nullopt if it cannot be sent.
    [[nodiscard]] std::optional<protocol::DropOffer> offer(const OutgoingDrop& drop);
    /// The answer to a request about one of the offers made here.
    [[nodiscard]] protocol::ClipboardData answer(const protocol::ClipboardFetch& fetch);
    /// Queues what the other computer dropped; it is saved on the transfer thread.
    void receive(protocol::DropOffer drop);

private:
    /// The guard to hold while touching files; std::nullopt if that must not be done.
    [[nodiscard]] std::optional<std::shared_ptr<void>> act_as_user() const;
    void run();
    void save(const protocol::DropOffer& drop);

    DropHooks m_hooks;
    SentDrops m_sent;
    std::shared_ptr<Fetcher> m_fetcher;
    Tell m_tell;
    std::mutex m_mutex; ///< Guards everything down to m_stopping.
    std::condition_variable m_arrived;
    std::deque<protocol::DropOffer> m_incoming;
    std::uint32_t m_last_id = protocol::k_drop_offer_bit;
    bool m_stopping = false;
    std::thread m_thread;
};

} // namespace viewport::clipboard

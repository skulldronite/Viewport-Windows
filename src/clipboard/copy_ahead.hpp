// Fetches the files of the other computer's copy before they are pasted.
//
// They go into a folder of their own under a cache root, named by their position in the offer,
// and appear nowhere else until a paste reads them from there. A paste that is quicker than the
// transfer waits for the rest, so it never gets a half file. The folder is removed with this
// object; one left behind by a crash is removed by the next remove_stale().

#pragma once

#include <windows.h>

#include <wil/resource.h>

#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

#include "protocol/bulk_messages.hpp"

namespace viewport::clipboard {

/// Thread-safe.
class CopyAhead {
public:
    struct Source {
        /// A piece from the other computer.
        std::function<std::optional<protocol::ClipboardData>(const protocol::ClipboardFetch&)>
            fetch;
        /// Held while files are touched; may be empty. A null result means they must not be.
        std::function<std::shared_ptr<void>()> as_user;
    };

    /// Starts fetching the offer's files into a new folder under `root`. nullptr if that cannot
    /// be done, or if the disk lacks room for the cache and the pasted copy together; the files
    /// are then fetched when pasted.
    [[nodiscard]] static std::shared_ptr<CopyAhead>
    start(const std::filesystem::path& root, protocol::ClipboardOffer offer, Source source);

    /// Removes the folders under `root` that no running instance holds.
    static void remove_stale(const std::filesystem::path& root) noexcept;

    CopyAhead(const CopyAhead&) = delete;
    CopyAhead& operator=(const CopyAhead&) = delete;
    CopyAhead(CopyAhead&&) = delete;
    CopyAhead& operator=(CopyAhead&&) = delete;
    ~CopyAhead();

    /// Up to `length` bytes of the file at `index`, from `offset`; waits for them to arrive.
    /// std::nullopt if they cannot be had.
    [[nodiscard]] std::optional<protocol::ClipboardData>
    read(std::uint32_t index, std::uint64_t offset, std::uint32_t length);

    /// Stops fetching and removes the file under way. What is complete can still be read.
    void cancel() noexcept;

    [[nodiscard]] const std::filesystem::path& folder() const noexcept { return m_folder; }

private:
    CopyAhead(
        std::filesystem::path folder,
        protocol::ClipboardOffer offer,
        Source source,
        wil::unique_hfile lock
    );

    void run() noexcept;
    /// False if the file could not be completed.
    [[nodiscard]] bool take(std::uint32_t index);
    [[nodiscard]] std::filesystem::path file_of(std::uint32_t index) const;
    [[nodiscard]] std::optional<std::shared_ptr<void>> act_as_user() const;
    /// Waits `time`, unless a reader is waiting or this is cancelled.
    void give_way(std::chrono::steady_clock::duration time);

    const std::filesystem::path m_folder;
    const protocol::ClipboardOffer m_offer;
    const Source m_source;
    wil::unique_hfile m_lock; ///< Open without sharing for as long as the folder is in use.
    std::mutex m_mutex;       ///< Guards everything down to m_over.
    std::condition_variable m_changed;
    std::vector<std::uint64_t> m_written; ///< Bytes on disk, by position in the offer.
    std::uint32_t m_readers_waiting = 0;
    bool m_cancelled = false;
    bool m_over = false; ///< No more will arrive.
    std::thread m_thread;
};

} // namespace viewport::clipboard

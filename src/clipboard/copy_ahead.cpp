#include "clipboard/copy_ahead.hpp"

#include <windows.h>

#include <wil/resource.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <memory>
#include <mutex>
#include <numeric>
#include <optional>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "common/log.hpp"
#include "protocol/bulk_messages.hpp"

namespace viewport::clipboard {

namespace {

constexpr const wchar_t* k_lock_name = L"lock";
/// Room left free beyond one copy of the files.
constexpr std::uint64_t k_spare_space = std::uint64_t{256} * 1024U * 1024U;
/// Longest pause between two pieces.
constexpr std::chrono::milliseconds k_longest_pause{100};
/// The unit in which a sparse file gives disk space back.
constexpr std::uint64_t k_sparse_unit = std::uint64_t{64} * 1024U;

[[nodiscard]] wil::unique_hfile open_lock(const std::filesystem::path& folder, DWORD how) {
    return wil::unique_hfile{CreateFileW(
        (folder / k_lock_name).c_str(),
        GENERIC_WRITE,
        0,
        nullptr,
        how,
        FILE_ATTRIBUTE_NORMAL,
        nullptr
    )};
}

[[nodiscard]] bool has_room(const std::filesystem::path& root, std::uint64_t size) noexcept {
    ULARGE_INTEGER free{};
    return GetDiskFreeSpaceExW(root.c_str(), &free, nullptr, nullptr) != FALSE
           && free.QuadPart > k_spare_space && free.QuadPart - k_spare_space >= size;
}

} // namespace

std::shared_ptr<CopyAhead>
CopyAhead::start(const std::filesystem::path& root, protocol::ClipboardOffer offer, Source source) {
    const auto user = source.as_user ? source.as_user() : nullptr;
    if (source.as_user && !user) {
        return nullptr;
    }
    const std::uint64_t total = std::accumulate(
        offer.files.begin(),
        offer.files.end(),
        std::uint64_t{0},
        [](std::uint64_t sum, const protocol::OfferedFile& file) { return sum + file.size; }
    );
    std::error_code error;
    std::filesystem::create_directories(root, error);
    if (error || offer.files.empty() || !has_room(root, total)) {
        return nullptr;
    }
    const auto folder = root
                        / (std::to_wstring(GetCurrentProcessId()) + L"-"
                           + std::to_wstring(GetTickCount64()) + L"-" + std::to_wstring(offer.id));
    if (!std::filesystem::create_directory(folder, error)) {
        return nullptr;
    }
    auto lock = open_lock(folder, CREATE_NEW);
    if (!lock) {
        std::filesystem::remove_all(folder, error);
        return nullptr;
    }
    std::shared_ptr<CopyAhead> ahead{
        new CopyAhead{folder, std::move(offer), std::move(source), std::move(lock)}
    };
    ahead->m_thread = std::thread{&CopyAhead::run, ahead.get()};
    return ahead;
}

void CopyAhead::remove_stale(const std::filesystem::path& root) noexcept try {
    std::error_code error;
    for (std::filesystem::directory_iterator entry{root, error};
         !error && entry != std::filesystem::directory_iterator{};
         entry.increment(error)) {
        // In use: the lock is there and cannot be opened.
        auto lock = open_lock(entry->path(), OPEN_EXISTING);
        if (lock || GetLastError() == ERROR_FILE_NOT_FOUND) {
            lock.reset();
            std::error_code ignored;
            std::filesystem::remove_all(entry->path(), ignored);
        }
    }
} catch (const std::exception& failure) {
    log::warning("old copies were not removed: {}", failure.what());
}

CopyAhead::CopyAhead(
    std::filesystem::path folder,
    protocol::ClipboardOffer offer,
    Source source,
    wil::unique_hfile lock
)
    : m_folder{std::move(folder)},
      m_offer{std::move(offer)},
      m_source{std::move(source)},
      m_lock{std::move(lock)},
      m_written(m_offer.files.size(), 0) {}

CopyAhead::~CopyAhead() {
    cancel();
    if (m_thread.joinable()) {
        m_thread.join();
    }
    try {
        if (const auto user = act_as_user()) {
            m_lock.reset();
            std::error_code ignored;
            std::filesystem::remove_all(m_folder, ignored);
        }
    } catch (const std::exception& failure) {
        log::warning("a cached copy was not removed: {}", failure.what());
    }
}

std::optional<std::shared_ptr<void>> CopyAhead::act_as_user() const {
    if (!m_source.as_user) {
        return std::shared_ptr<void>{};
    }
    auto user = m_source.as_user();
    if (!user) {
        return std::nullopt;
    }
    return user;
}

std::filesystem::path CopyAhead::file_of(std::uint32_t index) const {
    return m_folder / std::to_wstring(index);
}

void CopyAhead::cancel() noexcept {
    {
        const std::scoped_lock lock{m_mutex};
        m_cancelled = true;
    }
    m_changed.notify_all();
}

void CopyAhead::give_way(std::chrono::steady_clock::duration time) {
    std::unique_lock lock{m_mutex};
    m_changed.wait_for(
        lock, std::min<std::chrono::steady_clock::duration>(time, k_longest_pause), [this] {
            return m_cancelled || m_readers_waiting != 0;
        }
    );
}

void CopyAhead::run() noexcept {
    // The stream's video, sound and input come first.
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    try {
        if (const auto user = act_as_user()) {
            for (std::uint32_t index = 0; index < m_offer.files.size(); ++index) {
                if (!m_offer.files.at(index).directory && !take(index)) {
                    std::error_code ignored;
                    std::filesystem::remove(file_of(index), ignored);
                    const std::scoped_lock lock{m_mutex};
                    m_written.at(index) = 0;
                    break;
                }
            }
        }
    } catch (const std::exception& failure) {
        log::warning("copying ahead ended: {}", failure.what());
    }
    {
        const std::scoped_lock lock{m_mutex};
        m_over = true;
    }
    m_changed.notify_all();
}

bool CopyAhead::take(std::uint32_t index) {
    const std::uint64_t size = m_offer.files.at(index).size;
    const wil::unique_hfile file{CreateFileW(
        file_of(index).c_str(),
        GENERIC_WRITE,
        // Pastes read it, free what they read and remove it, all while it is written.
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr,
        CREATE_NEW,
        FILE_ATTRIBUTE_TEMPORARY,
        nullptr
    )};
    if (!file) {
        return false;
    }
    if (!make_sparse(file.get())) {
        m_sparse = false;
    }
    std::uint64_t offset = 0;
    while (offset < size) {
        {
            const std::scoped_lock lock{m_mutex};
            if (m_cancelled) {
                return false;
            }
        }
        const auto began = std::chrono::steady_clock::now();
        const auto length = static_cast<std::uint32_t>(
            std::min<std::uint64_t>(size - offset, protocol::k_max_bulk_read)
        );
        const auto piece = m_source.fetch({
            .request = 0,
            .offer = m_offer.id,
            .kind = protocol::FetchKind::File,
            .index = index,
            .offset = offset,
            .length = length,
        });
        DWORD written = 0;
        if (!piece || piece->total != size || piece->bytes.size() != length
            || WriteFile(file.get(), piece->bytes.data(), length, &written, nullptr) == FALSE
            || written != length) {
            return false;
        }
        offset += length;
        {
            const std::scoped_lock lock{m_mutex};
            m_written.at(index) = offset;
        }
        m_changed.notify_all();
        // As long a pause as the piece took leaves at least half of the link to the rest.
        give_way(std::chrono::steady_clock::now() - began);
    }
    return true;
}

std::optional<protocol::ClipboardData>
CopyAhead::from_source(std::uint32_t index, std::uint64_t offset, std::uint32_t length) const {
    return m_source.fetch({
        .request = 0,
        .offer = m_offer.id,
        .kind = protocol::FetchKind::File,
        .index = index,
        .offset = offset,
        .length = length,
    });
}

bool CopyAhead::released(std::uint32_t index, std::uint64_t offset) {
    const std::scoped_lock lock{m_release_mutex};
    const auto found = m_released.find(index);
    return found != m_released.end() && found->second.contains(offset);
}

std::optional<protocol::ClipboardData>
CopyAhead::read(std::uint32_t index, std::uint64_t offset, std::uint32_t length) {
    if (index >= m_offer.files.size() || offset >= m_offer.files.at(index).size) {
        return std::nullopt;
    }
    if (released(index, offset)) {
        return from_source(index, offset, length);
    }
    std::uint64_t ready = 0;
    bool cancelled = false;
    {
        std::unique_lock lock{m_mutex};
        ++m_readers_waiting;
        m_changed.notify_all();
        m_changed.wait(lock, [this, index, offset] {
            return m_cancelled || m_over || m_written.at(index) > offset;
        });
        --m_readers_waiting;
        ready = m_written.at(index);
        cancelled = m_cancelled;
    }
    if (ready <= offset) {
        if (cancelled) {
            return std::nullopt;
        }
        // The copy ahead gave up (a full disk, say): straight from the other computer.
        return from_source(index, offset, length);
    }
    if (auto data = take_cached(index, offset, std::min<std::uint64_t>(ready - offset, length))) {
        return data;
    }
    // Another paste may have taken it while this one waited.
    return released(index, offset) ? from_source(index, offset, length) : std::nullopt;
}

std::optional<protocol::ClipboardData>
CopyAhead::take_cached(std::uint32_t index, std::uint64_t offset, std::uint64_t length) {
    const auto user = act_as_user();
    if (!user) {
        return std::nullopt;
    }
    const std::scoped_lock lock{m_release_mutex};
    RangeSet& given = m_released[index];
    if (given.contains(offset)) {
        return std::nullopt;
    }
    wil::unique_hfile file{CreateFileW(
        file_of(index).c_str(),
        GENERIC_READ | GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr
    )};
    LARGE_INTEGER at{};
    at.QuadPart = static_cast<LONGLONG>(offset);
    const std::uint64_t size = m_offer.files.at(index).size;
    protocol::ClipboardData data{
        .request = 0,
        .status = protocol::FetchStatus::Ok,
        .total = size,
        .bytes = std::vector<std::byte>(
            static_cast<std::size_t>(std::min(length, given.next_after(offset) - offset))
        ),
    };
    DWORD got = 0;
    if (!file || SetFilePointerEx(file.get(), at, nullptr, FILE_BEGIN) == FALSE
        || ReadFile(
               file.get(), data.bytes.data(), static_cast<DWORD>(data.bytes.size()), &got, nullptr
           ) == FALSE
        || got != data.bytes.size()) {
        return std::nullopt;
    }
    // The unit before may have been freed only in part by the last read.
    const std::uint64_t from =
        std::max(given.start_with(offset), offset - std::min(offset, k_sparse_unit));
    if (m_sparse && free_range(file.get(), from, offset + got)) {
        given.add(offset, offset + got);
        if (given.start_with(size) == 0) {
            file.reset();
            DeleteFileW(file_of(index).c_str()); // all of it has been taken
        }
    }
    return data;
}

} // namespace viewport::clipboard

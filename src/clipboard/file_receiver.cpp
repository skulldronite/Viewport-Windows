#include "clipboard/file_receiver.hpp"

#include <windows.h>

#include <wil/resource.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <numeric>
#include <optional>
#include <ranges>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common/log.hpp"
#include "common/text.hpp"
#include "protocol/bulk_messages.hpp"
#include "protocol/offered_path.hpp"

namespace viewport::clipboard {

namespace {

/// Names tried for one item before giving up.
constexpr int k_max_name_attempts = 1000;

/// The form of a drive path that may be longer than MAX_PATH.
[[nodiscard]] std::wstring long_path(const std::filesystem::path& path) {
    const std::wstring& text = path.native();
    if (text.size() >= 3 && text.substr(1, 2) == LR"(:\)") {
        return LR"(\\?\)" + text;
    }
    return text;
}

/// "name.ext", then "name (2).ext", ... (a folder's name has no extension).
[[nodiscard]] std::filesystem::path
numbered(const std::filesystem::path& name, int attempt, bool directory) {
    if (attempt == 1) {
        return name;
    }
    const std::wstring number = L" (" + std::to_wstring(attempt) + L")";
    if (directory) {
        return name.native() + number;
    }
    return name.stem().native() + number + name.extension().native();
}

class Saver {
public:
    Saver(
        std::filesystem::path destination,
        std::uint64_t total,
        FetchPiece fetch,
        SaveProgress progress
    )
        : m_destination{std::move(destination)},
          m_total{total},
          m_fetch{std::move(fetch)},
          m_progress{std::move(progress)} {}

    [[nodiscard]] SaveResult save(std::uint32_t index, const protocol::OfferedFile& file);
    /// Removes everything created so far.
    void remove_created();
    /// After a cancel: removes the file that was being written, and those folders made for
    /// `unfinished` (that file and all after it) that are still empty.
    void remove_unfinished(std::span<const protocol::OfferedFile> unfinished);

private:
    /// Creates the file or folder under a free name; empty on failure.
    [[nodiscard]] std::filesystem::path
    create(const protocol::OfferedFile& file, wil::unique_hfile& handle);
    [[nodiscard]] SaveResult
    fill(std::uint32_t index, const protocol::OfferedFile& file, HANDLE handle);

    std::filesystem::path m_destination;
    std::uint64_t m_total;
    std::uint64_t m_done = 0;
    FetchPiece m_fetch;
    SaveProgress m_progress;
    /// Offered folder path -> the folder created for it.
    std::map<std::wstring, std::filesystem::path, std::less<>> m_folders;
    std::vector<std::pair<std::filesystem::path, bool>> m_created; ///< Path, is a folder.
};

std::filesystem::path Saver::create(const protocol::OfferedFile& file, wil::unique_hfile& handle) {
    const auto offered = to_wide(file.path);
    if (!offered || !protocol::is_safe_offered_path(file.path)) {
        return {};
    }
    const std::filesystem::path relative{*offered};
    std::filesystem::path parent = m_destination;
    const bool top = !relative.has_parent_path();
    if (!top) {
        // Only into a folder created by this transfer.
        const auto found = m_folders.find(relative.parent_path().native());
        if (found == m_folders.end()) {
            return {};
        }
        parent = found->second;
    }
    for (int attempt = 1; attempt <= k_max_name_attempts; ++attempt) {
        auto target = parent / numbered(relative.filename(), attempt, file.directory);
        bool made = false;
        if (file.directory) {
            made = CreateDirectoryW(long_path(target).c_str(), nullptr) != FALSE;
        } else {
            handle.reset(CreateFileW(
                long_path(target).c_str(),
                GENERIC_WRITE,
                0,
                nullptr,
                CREATE_NEW,
                FILE_ATTRIBUTE_NORMAL,
                nullptr
            ));
            made = handle.is_valid();
        }
        if (made) {
            m_created.emplace_back(target, file.directory);
            return target;
        }
        const DWORD error = GetLastError();
        // A folder that has the name refuses a file with ERROR_ACCESS_DENIED.
        const bool taken =
            error == ERROR_ALREADY_EXISTS || error == ERROR_FILE_EXISTS
            || GetFileAttributesW(long_path(target).c_str()) != INVALID_FILE_ATTRIBUTES;
        if (!taken || !top) {
            log::warning("a dropped item could not be created: error {}", error);
            return {};
        }
    }
    return {};
}

SaveResult Saver::fill(std::uint32_t index, const protocol::OfferedFile& file, HANDLE handle) {
    const std::wstring name = to_wide(file.path).value_or(L"");
    std::uint64_t offset = 0;
    while (offset < file.size) {
        if (const SaveStep step = m_progress(m_done, m_total, name); step != SaveStep::Continue) {
            return step == SaveStep::Cancel ? SaveResult::Cancelled : SaveResult::Failed;
        }
        const auto length = static_cast<std::uint32_t>(
            std::min<std::uint64_t>(file.size - offset, protocol::k_max_bulk_read)
        );
        const auto piece = m_fetch(index, offset, length);
        if (piece && piece->status == protocol::FetchStatus::Cancelled) {
            return SaveResult::Cancelled;
        }
        if (!piece || piece->status != protocol::FetchStatus::Ok || piece->total != file.size
            || piece->bytes.size() != length) {
            return SaveResult::Failed;
        }
        DWORD written = 0;
        if (WriteFile(handle, piece->bytes.data(), length, &written, nullptr) == FALSE
            || written != length) {
            return SaveResult::Failed;
        }
        offset += length;
        m_done += length;
    }
    constexpr unsigned k_half = 32;
    const FILETIME modified{
        .dwLowDateTime = static_cast<DWORD>(file.modified),
        .dwHighDateTime = static_cast<DWORD>(file.modified >> k_half),
    };
    if (file.modified != 0) {
        SetFileTime(handle, nullptr, nullptr, &modified);
    }
    return SaveResult::Saved;
}

SaveResult Saver::save(std::uint32_t index, const protocol::OfferedFile& file) {
    wil::unique_hfile handle;
    const auto target = create(file, handle);
    if (target.empty()) {
        return SaveResult::Failed;
    }
    if (file.directory) {
        m_folders.insert_or_assign(to_wide(file.path).value_or(L""), target);
        return SaveResult::Saved;
    }
    return fill(index, file, handle.get());
}

void Saver::remove_created() {
    for (const auto& [path, directory] : std::views::reverse(m_created)) {
        const std::wstring full = long_path(path);
        if (directory) {
            RemoveDirectoryW(full.c_str()); // only if empty: what others put there stays
        } else {
            DeleteFileW(full.c_str());
        }
    }
}

void Saver::remove_unfinished(std::span<const protocol::OfferedFile> unfinished) {
    // Only a file's content is fetched, so only a file can have been cancelled half way.
    if (!m_created.empty() && !m_created.back().second) {
        DeleteFileW(long_path(m_created.back().first).c_str());
    }
    std::set<std::wstring> awaited; // offered paths of the folders something was still to reach
    for (const auto& file : unfinished) {
        const std::filesystem::path offered{to_wide(file.path).value_or(L"")};
        for (auto folder = offered.parent_path(); !folder.empty(); folder = folder.parent_path()) {
            awaited.insert(folder.native());
        }
    }
    // Backwards, so that a folder is seen after those inside it.
    for (const auto& [offered, made] : std::views::reverse(m_folders)) {
        if (awaited.contains(offered)) {
            RemoveDirectoryW(long_path(made).c_str()); // only if empty
        }
    }
}

} // namespace

SaveResult save_files(
    std::span<const protocol::OfferedFile> files,
    const std::filesystem::path& destination,
    const FetchPiece& fetch,
    const SaveProgress& progress
) {
    const std::uint64_t total = std::accumulate(
        files.begin(),
        files.end(),
        std::uint64_t{0},
        [](std::uint64_t sum, const protocol::OfferedFile& file) { return sum + file.size; }
    );
    ULARGE_INTEGER free{};
    if (GetDiskFreeSpaceExW(destination.c_str(), &free, nullptr, nullptr) != FALSE
        && free.QuadPart < total) {
        return SaveResult::Failed;
    }
    Saver saver{destination, total, fetch, progress};
    SaveResult result = SaveResult::Saved;
    std::uint32_t index = 0;
    for (const auto& file : files) {
        result = saver.save(index, file);
        if (result == SaveResult::Cancelled) { // the file's handle is closed by now
            saver.remove_unfinished(files.subspan(index));
            break;
        }
        if (result == SaveResult::Failed) {
            saver.remove_created();
            break;
        }
        ++index;
    }
    return result;
}

} // namespace viewport::clipboard

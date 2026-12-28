#include "clipboard/local_offer.hpp"

#include <windows.h>

#include <shellapi.h>

#include <wil/resource.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <cwchar>
#include <filesystem>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "clipboard/file_list.hpp"
#include "clipboard/win32_clipboard.hpp"
#include "protocol/bulk_messages.hpp"

namespace viewport::clipboard {

namespace {

/// The files of a copy made in Explorer. The clipboard must be open.
[[nodiscard]] std::vector<std::filesystem::path> copied_files() {
    auto* const drop = static_cast<HDROP>(GetClipboardData(CF_HDROP));
    if (drop == nullptr) {
        return {};
    }
    constexpr UINT k_count_them = 0xFFFFFFFF;
    const UINT count = DragQueryFileW(drop, k_count_them, nullptr, 0);
    std::vector<std::filesystem::path> files;
    for (UINT index = 0; index < count && index <= protocol::k_max_offered_files; ++index) {
        std::wstring name(DragQueryFileW(drop, index, nullptr, 0), L'\0');
        DragQueryFileW(drop, index, name.data(), static_cast<UINT>(name.size() + 1));
        files.emplace_back(std::move(name));
    }
    return files;
}

[[nodiscard]] std::uint8_t formats_on_clipboard() noexcept {
    std::uint8_t formats = 0;
    for (std::uint8_t index = 0; index < protocol::k_clipboard_format_count; ++index) {
        const auto format = static_cast<protocol::ClipboardFormat>(index);
        if (IsClipboardFormatAvailable(win32_format(format)) != FALSE) {
            formats |= protocol::format_bit(format);
        }
    }
    return formats;
}

/// The bytes that count: text ends at its terminating zero, whatever the block's size.
[[nodiscard]] std::size_t
content_size(protocol::ClipboardFormat format, const void* data, std::size_t size) noexcept {
    if (format == protocol::ClipboardFormat::Text) {
        return wcsnlen(static_cast<const wchar_t*>(data), size / sizeof(wchar_t)) * sizeof(wchar_t);
    }
    if (format == protocol::ClipboardFormat::Html || format == protocol::ClipboardFormat::Rtf) {
        return strnlen(static_cast<const char*>(data), size);
    }
    return size;
}

/// Copies the piece of `whole` that the request asks for.
void copy_piece(
    std::span<const std::byte> whole,
    const protocol::ClipboardFetch& fetch,
    protocol::ClipboardData& data
) {
    data.total = whole.size();
    if (fetch.offset >= whole.size()) {
        return;
    }
    const auto rest = whole.subspan(static_cast<std::size_t>(fetch.offset));
    const auto piece = rest.first(std::min<std::size_t>(rest.size(), fetch.length));
    data.bytes.assign(piece.begin(), piece.end());
}

} // namespace

void LocalOffer::forget() noexcept {
    m_formats = 0;
    m_list = {};
    for (auto& entry : m_cache) {
        entry.reset();
    }
    m_file.reset();
}

bool LocalOffer::current() const noexcept {
    return !m_from_clipboard || GetClipboardSequenceNumber() == m_sequence;
}

std::optional<protocol::ClipboardOffer>
LocalOffer::offer_files(std::span<const std::filesystem::path> roots, std::uint32_t id) {
    const std::scoped_lock lock{m_mutex};
    forget();
    m_id = id;
    m_from_clipboard = false;
    auto list = list_files(roots);
    if (!list || list->files.empty()) {
        return std::nullopt;
    }
    m_list = std::move(*list);
    return protocol::ClipboardOffer{.id = m_id, .formats = 0, .files = m_list.files};
}

void LocalOffer::withdraw() noexcept {
    const std::scoped_lock lock{m_mutex};
    ++m_id;
    forget();
}

std::optional<protocol::ClipboardOffer> LocalOffer::capture(HWND window) {
    const std::scoped_lock lock{m_mutex};
    std::vector<std::filesystem::path> roots;
    std::uint8_t formats = 0;
    {
        const auto clipboard = open_clipboard(window);
        const DWORD sequence = GetClipboardSequenceNumber();
        if (sequence == m_sequence) {
            return std::nullopt; // announced twice, or only rendered on our request
        }
        m_sequence = sequence;
        if (clipboard && !clipboard_marked_private()) {
            roots = copied_files();
            formats = roots.empty() ? formats_on_clipboard() : std::uint8_t{0};
        }
    } // listing folders can take a while: not with the clipboard held
    ++m_id;
    forget();
    m_formats = formats;
    if (auto list = list_files(roots)) {
        m_list = std::move(*list);
    }
    return protocol::ClipboardOffer{.id = m_id, .formats = m_formats, .files = m_list.files};
}

protocol::ClipboardData LocalOffer::answer(const protocol::ClipboardFetch& fetch) {
    const std::scoped_lock lock{m_mutex};
    protocol::ClipboardData data{
        .request = fetch.request,
        .status = protocol::FetchStatus::Gone,
        .total = 0,
        .bytes = {},
    };
    if (fetch.offer != m_id) {
        return data;
    }
    data.status = fetch.kind == protocol::FetchKind::Format ? answer_format(fetch, data)
                                                            : answer_file(fetch, data);
    return data;
}

protocol::FetchStatus
LocalOffer::answer_format(const protocol::ClipboardFetch& fetch, protocol::ClipboardData& data) {
    if (fetch.index >= protocol::k_clipboard_format_count
        || (m_formats & (1U << fetch.index)) == 0) {
        return protocol::FetchStatus::Failed;
    }
    if (!m_cache.at(fetch.index)) {
        if (const auto status = render(fetch.index); status != protocol::FetchStatus::Ok) {
            return status;
        }
    } else if (GetClipboardSequenceNumber() != m_sequence) {
        return protocol::FetchStatus::Gone;
    }
    const auto& cached = m_cache.at(fetch.index);
    if (!cached) {
        return protocol::FetchStatus::Failed;
    }
    copy_piece(*cached, fetch, data);
    return protocol::FetchStatus::Ok;
}

protocol::FetchStatus LocalOffer::render(std::size_t format) {
    const auto clipboard = open_clipboard(nullptr);
    if (!clipboard) {
        return protocol::FetchStatus::Failed;
    }
    if (GetClipboardSequenceNumber() != m_sequence || clipboard_marked_private()) {
        return protocol::FetchStatus::Gone;
    }
    const auto kind = static_cast<protocol::ClipboardFormat>(format);
    HANDLE block = GetClipboardData(win32_format(kind)); // the source program renders it now
    // Rendering may count as a change; nobody else can make one while we hold the clipboard.
    m_sequence = GetClipboardSequenceNumber();
    if (block == nullptr) {
        return protocol::FetchStatus::Failed;
    }
    const GlobalView view{block};
    const std::size_t size = GlobalSize(block);
    if (view.data() == nullptr || size > protocol::k_max_offered_format_size) {
        return protocol::FetchStatus::Failed;
    }
    const auto* const first = static_cast<const std::byte*>(view.data());
    const std::span content{first, content_size(kind, view.data(), size)};
    m_cache.at(format).emplace(content.begin(), content.end());
    return protocol::FetchStatus::Ok;
}

protocol::FetchStatus
LocalOffer::answer_file(const protocol::ClipboardFetch& fetch, protocol::ClipboardData& data) {
    if (fetch.index >= m_list.files.size() || m_list.files.at(fetch.index).directory) {
        return protocol::FetchStatus::Failed;
    }
    if (!current()) {
        return protocol::FetchStatus::Gone;
    }
    const protocol::OfferedFile& offered = m_list.files.at(fetch.index);
    if (!m_file || m_file_index != fetch.index) {
        m_file.reset(CreateFileW(
            m_list.sources.at(fetch.index).c_str(),
            GENERIC_READ,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            nullptr,
            OPEN_EXISTING,
            FILE_FLAG_SEQUENTIAL_SCAN,
            nullptr
        ));
        m_file_index = fetch.index;
    }
    BY_HANDLE_FILE_INFORMATION now{};
    if (!m_file || GetFileInformationByHandle(m_file.get(), &now) == FALSE) {
        return protocol::FetchStatus::Failed;
    }
    constexpr unsigned k_half = 32;
    const std::uint64_t size = (std::uint64_t{now.nFileSizeHigh} << k_half) | now.nFileSizeLow;
    const std::uint64_t modified = (std::uint64_t{now.ftLastWriteTime.dwHighDateTime} << k_half)
                                   | now.ftLastWriteTime.dwLowDateTime;
    if (size != offered.size || modified != offered.modified) {
        return protocol::FetchStatus::Gone; // the file is not the one that was copied
    }
    data.total = size;
    if (fetch.offset >= size) {
        return protocol::FetchStatus::Ok;
    }
    data.bytes.resize(
        static_cast<std::size_t>(std::min<std::uint64_t>(size - fetch.offset, fetch.length))
    );
    const LARGE_INTEGER position{.QuadPart = static_cast<LONGLONG>(fetch.offset)};
    DWORD got = 0;
    if (SetFilePointerEx(m_file.get(), position, nullptr, FILE_BEGIN) == FALSE
        || ReadFile(
               m_file.get(), data.bytes.data(), static_cast<DWORD>(data.bytes.size()), &got, nullptr
           ) == FALSE
        || got != data.bytes.size()) {
        data.bytes.clear();
        return protocol::FetchStatus::Failed;
    }
    return protocol::FetchStatus::Ok;
}

} // namespace viewport::clipboard

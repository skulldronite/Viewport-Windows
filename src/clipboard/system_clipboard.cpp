#include "clipboard/system_clipboard.hpp"

#include <windows.h>

#include <wil/resource.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <cwchar>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "clipboard/clipboard_item.hpp"
#include "clipboard/clipboard_transfer.hpp"
#include "common/text.hpp"
#include "protocol/constants.hpp"
#include "protocol/control_messages.hpp"

namespace viewport::clipboard {

namespace {

using UniqueOpenClipboard = wil::unique_call<decltype(&::CloseClipboard), ::CloseClipboard>;

/// Another program may hold the clipboard for a moment, usually the one that just copied.
constexpr int k_open_attempts = 20;
constexpr DWORD k_open_retry_ms = 10;

/// A global memory block's address, for as long as this lives.
class GlobalView {
public:
    explicit GlobalView(HGLOBAL memory) noexcept : m_memory{memory}, m_data{GlobalLock(memory)} {}
    GlobalView(const GlobalView&) = delete;
    GlobalView& operator=(const GlobalView&) = delete;
    GlobalView(GlobalView&&) = delete;
    GlobalView& operator=(GlobalView&&) = delete;
    ~GlobalView() {
        if (m_data != nullptr) {
            GlobalUnlock(m_memory);
        }
    }
    /// nullptr if the block could not be locked.
    [[nodiscard]] void* data() const noexcept { return m_data; }

private:
    HGLOBAL m_memory;
    void* m_data;
};

[[nodiscard]] std::optional<UniqueOpenClipboard> open(HWND window) noexcept {
    for (int attempt = 0; attempt < k_open_attempts; ++attempt) {
        if (OpenClipboard(window) != FALSE) {
            return std::optional<UniqueOpenClipboard>{std::in_place};
        }
        Sleep(k_open_retry_ms);
    }
    return std::nullopt;
}

/// The formats a program sets to keep what it copied out of clipboard histories and tools.
[[nodiscard]] bool marked_private() noexcept {
    for (const auto* name :
         {L"ExcludeClipboardContentFromMonitorProcessing", L"Clipboard Viewer Ignore"}) {
        if (IsClipboardFormatAvailable(RegisterClipboardFormatW(name)) != FALSE) {
            return true;
        }
    }
    for (const auto* name : {L"CanIncludeInClipboardHistory", L"CanUploadToCloudClipboard"}) {
        const UINT format = RegisterClipboardFormatW(name);
        if (IsClipboardFormatAvailable(format) == FALSE) {
            continue;
        }
        HANDLE data = GetClipboardData(format);
        const GlobalView view{data};
        DWORD allowed = 0;
        if (view.data() == nullptr || GlobalSize(data) < sizeof(allowed)) {
            return true; // unreadable: assume the program meant it
        }
        std::memcpy(&allowed, view.data(), sizeof(allowed));
        if (allowed == 0) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] std::optional<ClipboardItem> read_text() {
    HANDLE data = GetClipboardData(CF_UNICODETEXT);
    if (data == nullptr) {
        return std::nullopt;
    }
    const GlobalView view{data};
    const auto* const characters = static_cast<const wchar_t*>(view.data());
    if (characters == nullptr) {
        return std::nullopt;
    }
    const std::size_t length = wcsnlen(characters, GlobalSize(data) / sizeof(wchar_t));
    if (length > protocol::k_max_clipboard_text_size) {
        return std::nullopt; // UTF-8 is at least one byte per unit
    }
    const auto text = to_utf8(std::wstring_view{characters, length});
    if (!text) {
        return std::nullopt;
    }
    const auto bytes = std::as_bytes(std::span{*text});
    return ClipboardItem{.bytes = {bytes.begin(), bytes.end()}};
}

/// A 32-bit, uncompressed description; a negative height asks for the top row first.
[[nodiscard]] BITMAPINFOHEADER bitmap_header(LONG width, LONG height) noexcept {
    return BITMAPINFOHEADER{
        .biSize = sizeof(BITMAPINFOHEADER),
        .biWidth = width,
        .biHeight = height,
        .biPlanes = 1,
        .biBitCount = 32,
        .biCompression = BI_RGB,
    };
}

[[nodiscard]] std::optional<ClipboardItem> read_picture() {
    // Windows converts whatever bitmap format was offered; GDI then gives plain pixels, so no
    // clipboard-supplied header is ever parsed here.
    auto* const bitmap = static_cast<HBITMAP>(GetClipboardData(CF_BITMAP));
    BITMAP shape{};
    if (bitmap == nullptr || GetObjectW(bitmap, sizeof(shape), &shape) == 0 || shape.bmWidth < 1
        || shape.bmHeight < 1
        || std::cmp_greater(shape.bmWidth, protocol::k_max_clipboard_image_dimension)
        || std::cmp_greater(shape.bmHeight, protocol::k_max_clipboard_image_dimension)) {
        return std::nullopt;
    }
    const std::uint64_t pixels = std::uint64_t{static_cast<std::uint32_t>(shape.bmWidth)}
                                 * static_cast<std::uint32_t>(shape.bmHeight);
    if (pixels > protocol::k_max_clipboard_image_pixels) {
        return std::nullopt;
    }
    ClipboardItem item{
        .kind = protocol::ClipboardKind::Image,
        .width = static_cast<std::uint16_t>(shape.bmWidth),
        .height = static_cast<std::uint16_t>(shape.bmHeight),
        .bytes = std::vector<std::byte>(pixels * protocol::k_clipboard_bytes_per_pixel),
    };
    BITMAPINFO info{.bmiHeader = bitmap_header(shape.bmWidth, -shape.bmHeight), .bmiColors = {}};
    const wil::unique_hdc_window screen{GetDC(nullptr)};
    const int rows = GetDIBits(
        screen.get(),
        bitmap,
        0,
        static_cast<UINT>(shape.bmHeight),
        item.bytes.data(),
        &info,
        DIB_RGB_COLORS
    );
    if (rows != shape.bmHeight) {
        return std::nullopt;
    }
    return item;
}

/// Puts a global memory block holding `head` then `body` on the open clipboard.
[[nodiscard]] bool
set_data(UINT format, std::span<const std::byte> head, std::span<const std::byte> body) {
    wil::unique_hglobal memory{GlobalAlloc(GMEM_MOVEABLE, head.size() + body.size())};
    if (!memory) {
        return false;
    }
    {
        const GlobalView view{memory.get()};
        if (view.data() == nullptr) {
            return false;
        }
        const std::span target{static_cast<std::byte*>(view.data()), head.size() + body.size()};
        std::ranges::copy(body, std::ranges::copy(head, target.begin()).out);
    }
    if (SetClipboardData(format, memory.get()) == nullptr) {
        return false;
    }
    static_cast<void>(memory.release()); // the clipboard owns it now
    return true;
}

[[nodiscard]] bool set_text(const std::wstring& text) {
    // The terminating zero goes along.
    return set_data(CF_UNICODETEXT, {}, std::as_bytes(std::span{text.c_str(), text.size() + 1}));
}

[[nodiscard]] bool set_picture(const ClipboardItem& item) {
    // A positive height (bottom row first) is the form every program understands.
    const BITMAPINFOHEADER header = bitmap_header(item.width, item.height);
    const std::size_t stride = std::size_t{item.width} * protocol::k_clipboard_bytes_per_pixel;
    std::vector<std::byte> flipped;
    flipped.reserve(item.bytes.size());
    for (std::size_t row = item.height; row > 0; --row) {
        const auto line = std::span{item.bytes}.subspan((row - 1) * stride, stride);
        flipped.insert(flipped.end(), line.begin(), line.end());
    }
    return set_data(CF_DIB, std::as_bytes(std::span{&header, 1}), flipped);
}

} // namespace

std::optional<ClipboardItem> read_clipboard(HWND window) {
    const auto clipboard = open(window);
    if (!clipboard || marked_private()) {
        return std::nullopt;
    }
    std::optional<ClipboardItem> item;
    if (IsClipboardFormatAvailable(CF_UNICODETEXT) != FALSE) {
        item = read_text();
    } else if (IsClipboardFormatAvailable(CF_BITMAP) != FALSE) {
        item = read_picture();
    }
    if (!item || !is_sendable(*item)) {
        return std::nullopt;
    }
    return item;
}

bool write_clipboard(HWND window, const ClipboardItem& item) {
    if (!is_sendable(item)) {
        return false;
    }
    std::wstring text;
    if (item.kind == protocol::ClipboardKind::Text) {
        std::string utf8(item.bytes.size(), '\0');
        std::memcpy(utf8.data(), item.bytes.data(), item.bytes.size());
        auto wide = to_wide(utf8); // rejects invalid UTF-8 from the other side
        if (!wide) {
            return false;
        }
        text = std::move(*wide);
    }
    const auto clipboard = open(window);
    if (!clipboard || EmptyClipboard() == FALSE) {
        return false;
    }
    return item.kind == protocol::ClipboardKind::Text ? set_text(text) : set_picture(item);
}

} // namespace viewport::clipboard

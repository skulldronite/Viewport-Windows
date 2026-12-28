#include "clipboard/win32_clipboard.hpp"

#include <windows.h>

#include <cstring>
#include <optional>
#include <utility>

#include "protocol/bulk_messages.hpp"

namespace viewport::clipboard {

namespace {

/// Another program may hold the clipboard for a moment, usually the one that just copied.
constexpr int k_open_attempts = 20;
constexpr DWORD k_open_retry_ms = 10;

} // namespace

std::optional<OpenedClipboard> open_clipboard(HWND window) noexcept {
    for (int attempt = 0; attempt < k_open_attempts; ++attempt) {
        if (OpenClipboard(window) != FALSE) {
            return std::optional<OpenedClipboard>{std::in_place};
        }
        Sleep(k_open_retry_ms);
    }
    return std::nullopt;
}

bool clipboard_marked_private() noexcept {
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

UINT win32_format(protocol::ClipboardFormat format) noexcept {
    switch (format) {
        case protocol::ClipboardFormat::Text:
            return CF_UNICODETEXT;
        case protocol::ClipboardFormat::Html:
            return RegisterClipboardFormatW(L"HTML Format");
        case protocol::ClipboardFormat::Rtf:
            return RegisterClipboardFormatW(L"Rich Text Format");
        case protocol::ClipboardFormat::Png:
            return RegisterClipboardFormatW(L"PNG");
        case protocol::ClipboardFormat::Dib:
            return CF_DIBV5;
    }
    return 0;
}

} // namespace viewport::clipboard

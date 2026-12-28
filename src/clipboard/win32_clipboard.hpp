// Small helpers around the Win32 clipboard that both sharing modes use.

#pragma once

#include <windows.h>

#include <wil/resource.h>

#include <optional>

#include "protocol/bulk_messages.hpp"

namespace viewport::clipboard {

/// The clipboard while it is open; closing it is automatic.
using OpenedClipboard = wil::unique_call<decltype(&::CloseClipboard), ::CloseClipboard>;

/// Waits briefly for another program that holds the clipboard. `window` may be nullptr for
/// reading only.
[[nodiscard]] std::optional<OpenedClipboard> open_clipboard(HWND window) noexcept;

/// Whether the content carries the formats a program sets to keep it out of clipboard
/// histories and tools, as password managers do. The clipboard must be open.
[[nodiscard]] bool clipboard_marked_private() noexcept;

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

/// The Windows clipboard format of one of the formats that can be offered.
[[nodiscard]] UINT win32_format(protocol::ClipboardFormat format) noexcept;

} // namespace viewport::clipboard

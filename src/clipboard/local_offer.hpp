// What this computer's clipboard currently offers to the other one, and the answers to its
// requests for pieces of it.
//
// The other computer can only name things in the current offer, by number. Nothing is read
// until it is asked for, and every request is refused once the clipboard or a file changed.

#pragma once

#include <windows.h>

#include <wil/resource.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <optional>
#include <span>
#include <vector>

#include "clipboard/file_list.hpp"
#include "protocol/bulk_messages.hpp"

namespace viewport::clipboard {

/// Thread-safe.
class LocalOffer {
public:
    /// Looks at the clipboard after it changed. The offer to send, which is empty if there is
    /// nothing that may be shared; std::nullopt if the content is still what was last offered.
    /// `window` belongs to this thread.
    [[nodiscard]] std::optional<protocol::ClipboardOffer> capture(HWND window);

    /// Offers files that were dragged, whatever the clipboard does; `id` names the offer.
    /// std::nullopt if there is nothing to offer or too much of it.
    [[nodiscard]] std::optional<protocol::ClipboardOffer>
    offer_files(std::span<const std::filesystem::path> roots, std::uint32_t id);

    /// Makes every later request fail, as after the clipboard was taken by the other computer.
    void withdraw() noexcept;

    [[nodiscard]] protocol::ClipboardData answer(const protocol::ClipboardFetch& fetch);

private:
    [[nodiscard]] protocol::FetchStatus
    answer_format(const protocol::ClipboardFetch& fetch, protocol::ClipboardData& data);
    [[nodiscard]] protocol::FetchStatus
    answer_file(const protocol::ClipboardFetch& fetch, protocol::ClipboardData& data);
    /// Reads a format from the clipboard into the cache.
    [[nodiscard]] protocol::FetchStatus render(std::size_t format);
    void forget() noexcept;
    /// False once the clipboard changed, for an offer made from it.
    [[nodiscard]] bool current() const noexcept;

    std::mutex m_mutex; ///< Guards everything below.
    std::uint32_t m_id = 0;
    DWORD m_sequence = 0; ///< The clipboard the offer was made from.
    bool m_from_clipboard = true;
    std::uint8_t m_formats = 0;
    FileList m_list;
    std::array<std::optional<std::vector<std::byte>>, protocol::k_clipboard_format_count> m_cache;
    wil::unique_hfile m_file; ///< The file last read, kept open for its next piece.
    std::uint32_t m_file_index = 0;
};

} // namespace viewport::clipboard

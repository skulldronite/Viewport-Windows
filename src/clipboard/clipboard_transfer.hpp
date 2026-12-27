// Getting a clipboard item across the control channel: compressed as a whole, cut into pieces
// (protocol::ClipboardChunk), and put together again on the other side.
//
// Everything here treats the received pieces as untrusted: they are bounds-checked when the
// message is read (protocol/clipboard_chunk.hpp), the assembler only accepts them in order, and
// unpacking must produce exactly the declared number of bytes.

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "clipboard/clipboard_item.hpp"
#include "protocol/control_messages.hpp"

namespace viewport::clipboard {

/// A compressed item, ready to send or just received.
struct PackedItem {
    protocol::ClipboardKind kind = protocol::ClipboardKind::Text;
    std::uint16_t width = 0;
    std::uint16_t height = 0;
    std::uint32_t size = 0; ///< Bytes before compression.
    std::vector<std::byte> packed;
};

/// Whether an item is within the limits of protocol/constants.hpp and its size fits its shape.
[[nodiscard]] bool is_sendable(const ClipboardItem& item) noexcept;

/// std::nullopt if the item is not sendable or cannot be compressed.
[[nodiscard]] std::optional<PackedItem> pack(const ClipboardItem& item);

/// std::nullopt if the data does not decompress to exactly the declared size.
[[nodiscard]] std::optional<ClipboardItem> unpack(const PackedItem& item);

/// The piece of `item` that starts at `offset`, which must be below item.packed.size().
[[nodiscard]] protocol::ClipboardChunk
make_chunk(const PackedItem& item, std::uint32_t transfer, std::size_t offset);

/// Puts received pieces together. Not thread-safe.
class ClipboardAssembler {
public:
    /// The whole item once its last piece arrives. A piece with offset 0 starts a new item; a
    /// piece that does not continue the current one discards it.
    [[nodiscard]] std::optional<PackedItem> add(const protocol::ClipboardChunk& chunk);

private:
    [[nodiscard]] bool continues(const protocol::ClipboardChunk& chunk) const noexcept;

    PackedItem m_item;
    std::uint32_t m_transfer = 0;
    std::uint32_t m_expected = 0; ///< Packed size of the item being built; 0 when there is none.
};

} // namespace viewport::clipboard

#include "clipboard/clipboard_transfer.hpp"

#include <windows.h>

#include <compressapi.h>

#include <wil/resource.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "clipboard/clipboard_item.hpp"
#include "protocol/constants.hpp"
#include "protocol/control_messages.hpp"

namespace viewport::clipboard {

namespace {

using UniqueCompressor =
    wil::unique_any<COMPRESSOR_HANDLE, decltype(&::CloseCompressor), ::CloseCompressor>;
using UniqueDecompressor =
    wil::unique_any<DECOMPRESSOR_HANDLE, decltype(&::CloseDecompressor), ::CloseDecompressor>;

/// Fast enough for a screenshot between two heartbeats, and shrinks screen content well.
constexpr DWORD k_algorithm = COMPRESS_ALGORITHM_XPRESS_HUFF;
/// What compressing something incompressible may add.
constexpr std::size_t k_packing_room = std::size_t{1024} * 1024U;

[[nodiscard]] bool valid_shape(
    protocol::ClipboardKind kind, std::uint16_t width, std::uint16_t height, std::size_t size
) noexcept {
    if (kind == protocol::ClipboardKind::Text) {
        return width == 0 && height == 0 && size >= 1
               && size <= protocol::k_max_clipboard_text_size;
    }
    const std::uint64_t pixels = std::uint64_t{width} * height;
    return width <= protocol::k_max_clipboard_image_dimension
           && height <= protocol::k_max_clipboard_image_dimension && pixels >= 1
           && pixels <= protocol::k_max_clipboard_image_pixels
           && size == pixels * protocol::k_clipboard_bytes_per_pixel;
}

} // namespace

bool is_sendable(const ClipboardItem& item) noexcept {
    return valid_shape(item.kind, item.width, item.height, item.bytes.size());
}

std::optional<PackedItem> pack(const ClipboardItem& item) {
    UniqueCompressor compressor;
    if (!is_sendable(item) || CreateCompressor(k_algorithm, nullptr, compressor.put()) == FALSE) {
        return std::nullopt;
    }
    // Room for something incompressible, not for the largest item there could be.
    std::vector<std::byte> packed(
        std::min<std::size_t>(
            item.bytes.size() + k_packing_room, protocol::k_max_clipboard_packed_size
        )
    );
    SIZE_T used = 0;
    if (Compress(
            compressor.get(),
            item.bytes.data(),
            item.bytes.size(),
            packed.data(),
            packed.size(),
            &used
        )
        == FALSE) {
        return std::nullopt;
    }
    packed.resize(used);
    packed.shrink_to_fit();
    return PackedItem{
        .kind = item.kind,
        .width = item.width,
        .height = item.height,
        .size = static_cast<std::uint32_t>(item.bytes.size()),
        .packed = std::move(packed),
    };
}

std::optional<ClipboardItem> unpack(const PackedItem& item) {
    UniqueDecompressor decompressor;
    if (!valid_shape(item.kind, item.width, item.height, item.size) || item.packed.empty()
        || CreateDecompressor(k_algorithm, nullptr, decompressor.put()) == FALSE) {
        return std::nullopt;
    }
    std::vector<std::byte> bytes(item.size);
    SIZE_T used = 0;
    if (Decompress(
            decompressor.get(),
            item.packed.data(),
            item.packed.size(),
            bytes.data(),
            bytes.size(),
            &used
        ) == FALSE
        || used != bytes.size()) {
        return std::nullopt;
    }
    return ClipboardItem{
        .kind = item.kind,
        .width = item.width,
        .height = item.height,
        .bytes = std::move(bytes),
    };
}

protocol::ClipboardChunk
make_chunk(const PackedItem& item, std::uint32_t transfer, std::size_t offset) {
    const auto rest = std::span{item.packed}.subspan(offset);
    const auto piece = rest.first(std::min(rest.size(), protocol::k_max_clipboard_chunk_size));
    return protocol::ClipboardChunk{
        .transfer = transfer,
        .kind = item.kind,
        .width = item.width,
        .height = item.height,
        .size = item.size,
        .packed_size = static_cast<std::uint32_t>(item.packed.size()),
        .offset = static_cast<std::uint32_t>(offset),
        .data = {piece.begin(), piece.end()},
    };
}

bool ClipboardAssembler::continues(const protocol::ClipboardChunk& chunk) const noexcept {
    return m_expected != 0 && chunk.transfer == m_transfer && chunk.packed_size == m_expected
           && chunk.offset == m_item.packed.size() && chunk.kind == m_item.kind
           && chunk.width == m_item.width && chunk.height == m_item.height
           && chunk.size == m_item.size;
}

std::optional<PackedItem> ClipboardAssembler::add(const protocol::ClipboardChunk& chunk) {
    if (chunk.offset == 0) {
        m_item = PackedItem{
            .kind = chunk.kind,
            .width = chunk.width,
            .height = chunk.height,
            .size = chunk.size,
            .packed = {},
        };
        m_transfer = chunk.transfer;
        m_expected = std::min(chunk.packed_size, protocol::k_max_clipboard_packed_size);
    }
    // The buffer grows with what actually arrives, never with what a piece merely announces.
    if (!continues(chunk) || chunk.data.size() > m_expected - m_item.packed.size()) {
        m_expected = 0;
        m_item = {};
        return std::nullopt;
    }
    m_item.packed.insert(m_item.packed.end(), chunk.data.begin(), chunk.data.end());
    if (m_item.packed.size() < m_expected) {
        return std::nullopt;
    }
    m_expected = 0;
    return std::exchange(m_item, {});
}

} // namespace viewport::clipboard

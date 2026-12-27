#include "protocol/clipboard_chunk.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>

#include "common/byte_io.hpp"
#include "protocol/constants.hpp"
#include "protocol/control_messages.hpp"

namespace viewport::protocol {

namespace {

[[nodiscard]] std::optional<ClipboardKind> read_kind(ByteReader& reader) noexcept {
    const auto raw = reader.read<std::uint8_t>();
    if (!raw) {
        return std::nullopt;
    }
    switch (*raw) {
        case std::to_underlying(ClipboardKind::Text):
            return ClipboardKind::Text;
        case std::to_underlying(ClipboardKind::Image):
            return ClipboardKind::Image;
        default:
            return std::nullopt;
    }
}

/// Whether the item's declared shape and size are ones this program would send.
[[nodiscard]] bool valid_item(const ClipboardChunk& chunk) noexcept {
    if (chunk.kind == ClipboardKind::Text) {
        return chunk.width == 0 && chunk.height == 0 && chunk.size >= 1
               && chunk.size <= k_max_clipboard_text_size;
    }
    const std::uint64_t pixels = std::uint64_t{chunk.width} * chunk.height;
    return chunk.width <= k_max_clipboard_image_dimension
           && chunk.height <= k_max_clipboard_image_dimension && pixels >= 1
           && pixels <= k_max_clipboard_image_pixels
           && chunk.size == pixels * k_clipboard_bytes_per_pixel;
}

} // namespace

void write_clipboard_chunk(ByteWriter& writer, const ClipboardChunk& message) {
    writer.write(message.transfer);
    writer.write(std::to_underlying(message.kind));
    writer.write(message.width);
    writer.write(message.height);
    writer.write(message.size);
    writer.write(message.packed_size);
    writer.write(message.offset);
    writer.write_bytes(message.data);
}

std::optional<ClipboardChunk> read_clipboard_chunk(ByteReader& reader) {
    const auto transfer = reader.read<std::uint32_t>();
    const auto kind = read_kind(reader);
    const auto width = reader.read<std::uint16_t>();
    const auto height = reader.read<std::uint16_t>();
    const auto size = reader.read<std::uint32_t>();
    const auto packed_size = reader.read<std::uint32_t>();
    const auto offset = reader.read<std::uint32_t>();
    if (!transfer || !kind || !width || !height || !size || !packed_size || !offset) {
        return std::nullopt;
    }
    const auto data = reader.read_remaining();
    ClipboardChunk chunk{
        .transfer = *transfer,
        .kind = *kind,
        .width = *width,
        .height = *height,
        .size = *size,
        .packed_size = *packed_size,
        .offset = *offset,
        .data = {},
    };
    const bool fits = !data.empty() && data.size() <= k_max_clipboard_chunk_size
                      && chunk.packed_size <= k_max_clipboard_packed_size
                      && std::uint64_t{chunk.offset} + data.size() <= chunk.packed_size;
    if (!fits || !valid_item(chunk)) {
        return std::nullopt;
    }
    chunk.data.assign(data.begin(), data.end());
    return chunk;
}

} // namespace viewport::protocol

// The wire form of ClipboardChunk.
//
// u32 transfer, u8 kind, u16 width, u16 height, u32 size, u32 packed size, u32 offset, then the
// data to the end of the message. Reading checks every size against the limits in constants.hpp,
// so a receiver can trust them before it allocates anything.

#pragma once

#include <optional>

#include "common/byte_io.hpp"
#include "protocol/control_messages.hpp"

namespace viewport::protocol {

void write_clipboard_chunk(ByteWriter& writer, const ClipboardChunk& message);

/// std::nullopt if the payload is short or any field is out of range.
[[nodiscard]] std::optional<ClipboardChunk> read_clipboard_chunk(ByteReader& reader);

} // namespace viewport::protocol

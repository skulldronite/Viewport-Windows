// The wire form of StreamRequest and StreamStarted, the two messages that set up a stream.
//
// StreamRequest: u8 codec preference, u8 decoder bits (H.264, HEVC), u16 width, u16 height,
// u8 frame rate, u32 bitrate in kbps (0 = automatic), u8 audio flag, u16 display zoom in percent
// (0 = leave the PC's screen alone), u8 full-colour flag, u8 encoder effort (1..7),
// u8 shared-clipboard mode, u8 separate-tile-icon flag, u8 send-copies-at-once flag.
// StreamStarted: u8 codec, u16 width, u16 height, u8 frame rate, u32 bitrate, u8 audio flag,
// u8 full-colour flag, then the video problem and the computer name, each as u16 length and UTF-8.
// Reading validates every field, so a decoded message is always usable.

#pragma once

#include <optional>

#include "common/byte_io.hpp"
#include "protocol/control_messages.hpp"

namespace viewport::protocol {

void write_stream_request(ByteWriter& writer, const StreamRequest& message);
void write_stream_started(ByteWriter& writer, const StreamStarted& message);

/// std::nullopt if the payload is short or any field is out of range.
[[nodiscard]] std::optional<StreamRequest> read_stream_request(ByteReader& reader);
[[nodiscard]] std::optional<StreamStarted> read_stream_started(ByteReader& reader);

} // namespace viewport::protocol

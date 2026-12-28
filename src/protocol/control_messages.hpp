// Messages on the encrypted TCP control channel.
//
// Wire format of one message (before encryption): u16 type, then that type's payload; all
// integers little-endian. Decoding is strict: unknown types, out-of-range values and trailing
// bytes are rejected, so every decoded message is valid by construction.

#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <variant>
#include <vector>

#include "common/error.hpp"
#include "protocol/constants.hpp"

namespace viewport::protocol {

// NOLINTNEXTLINE(performance-enum-size): matches the u16 wire field, leaving room for new types.
enum class MessageType : std::uint16_t {
    StreamRequest = 0x0001,
    StreamStarted = 0x0002,
    KeyframeRequest = 0x0003,
    Ping = 0x0004,
    Pong = 0x0005,
    Disconnect = 0x0006,
    SecureAttention = 0x0007,
    CursorShape = 0x0008,
    CursorVisibility = 0x0009,
    ClientStats = 0x000A,
    ClipboardChunk = 0x000B,
    LockWorkstation = 0x000C,
};

/// How the client wants the two clipboards shared.
enum class ClipboardMode : std::uint8_t {
    Off = 0,
    TextAndImages = 1, ///< Sent as soon as it is copied (ClipboardChunk).
    Everything = 2,    ///< Formats and files, fetched when pasted (bulk_messages.hpp).
};

enum class ClipboardKind : std::uint8_t {
    Text = 1,  ///< UTF-8.
    Image = 2, ///< 32-bit BGRA pixels, top row first.
};

enum class Codec : std::uint8_t {
    H264 = 1,
    Hevc = 2,
};

enum class CodecPreference : std::uint8_t {
    Automatic = 0, ///< Host picks the best codec the client can decode (HEVC first).
    H264 = 1,
    Hevc = 2,
};

enum class DisconnectReason : std::uint8_t {
    UserRequested = 1,
    HostShuttingDown = 2,
    ProtocolError = 3,
    Timeout = 4,
};

/// Client -> host: the stream the client wants. Sent after the handshake and on settings changes.
struct StreamRequest {
    static constexpr MessageType k_type = MessageType::StreamRequest;

    CodecPreference preference = CodecPreference::Automatic;
    bool decodes_h264 = false; ///< Client has a hardware H.264 decoder.
    bool decodes_hevc = false; ///< Client has a hardware HEVC Main (8-bit) decoder.
    std::uint16_t width = 0;   ///< Desired size; the host keeps its aspect ratio within it.
    std::uint16_t height = 0;
    std::uint8_t frame_rate = 0;
    std::uint32_t bitrate_kbps = 0; ///< k_automatic_bitrate, or a fixed choice in range.
    bool audio = false;             ///< Also send the PC's sound (see protocol/audio_packet.hpp).
    /// Not 0: give the PC's screen the size above and this zoom for the session.
    std::uint16_t display_scale_percent = 0;
    bool full_colour = false; ///< Send every chroma sample (see protocol/full_colour.hpp).
    /// The encoder's speed against quality, k_min_encoder_effort to k_max_encoder_effort.
    std::uint8_t encoder_effort = k_default_encoder_effort;
    ClipboardMode clipboard = ClipboardMode::Off;
    /// Show the PC's "Send To PC" tile under a taskbar icon of its own.
    bool separate_tile_icon = false;
    /// With ClipboardMode::Everything: files copied on the client cross as soon as they are
    /// copied, not when they are pasted.
    bool send_copies_at_once = false;

    bool operator==(const StreamRequest&) const = default;
};

/// Longest StreamStarted::video_problem, in bytes.
inline constexpr std::size_t k_max_video_problem_bytes = 600;
/// Longest StreamStarted::computer_name, in bytes.
inline constexpr std::size_t k_max_computer_name_bytes = 256;

/// Host -> client: the stream as actually configured.
struct StreamStarted {
    static constexpr MessageType k_type = MessageType::StreamStarted;

    Codec codec = Codec::H264;
    std::uint16_t width = 0; ///< Always even (NV12 subsampling).
    std::uint16_t height = 0;
    std::uint8_t frame_rate = 0;
    std::uint32_t bitrate_kbps = 0;
    bool audio = false; ///< The PC's sound is being sent (audio was asked for and could start).
    /// Empty while video is sent. Otherwise why the host could not start it (UTF-8, at most
    /// k_max_video_problem_bytes), for the laptop to show; the stream fields then describe the
    /// stream it would have sent.
    std::string video_problem;
    bool full_colour = false; ///< The coded frames are laid out as protocol/full_colour.hpp says.
    /// The host computer's name, for the client's list of saved PCs.
    std::string computer_name;

    bool operator==(const StreamStarted&) const = default;
};

/// Client -> host: the decoder lost sync (e.g. after packet loss); send a keyframe.
struct KeyframeRequest {
    static constexpr MessageType k_type = MessageType::KeyframeRequest;

    bool operator==(const KeyframeRequest&) const = default;
};

/// Round-trip and clock-offset probe; either side may send it.
struct Ping {
    static constexpr MessageType k_type = MessageType::Ping;

    std::uint32_t sequence = 0;
    std::uint64_t sent_at_us = 0; ///< Sender's monotonic clock.

    bool operator==(const Ping&) const = default;
};

struct Pong {
    static constexpr MessageType k_type = MessageType::Pong;

    std::uint32_t sequence = 0;        ///< Copied from the Ping.
    std::uint64_t ping_sent_at_us = 0; ///< Copied from the Ping.
    std::uint64_t replied_at_us = 0;   ///< Responder's monotonic clock.

    bool operator==(const Pong&) const = default;
};

/// Either side: the session is ending; the connection closes after this.
struct Disconnect {
    static constexpr MessageType k_type = MessageType::Disconnect;

    DisconnectReason reason = DisconnectReason::UserRequested;

    bool operator==(const Disconnect&) const = default;
};

/// Client -> host: send Ctrl+Alt+Del (the toolbar button).
struct SecureAttention {
    static constexpr MessageType k_type = MessageType::SecureAttention;

    bool operator==(const SecureAttention&) const = default;
};

/// Client -> host: lock the PC, as Win+L there would (the toolbar button).
struct LockWorkstation {
    static constexpr MessageType k_type = MessageType::LockWorkstation;

    bool operator==(const LockWorkstation&) const = default;
};

/// Largest cursor sent, per side; the host shrinks bigger ones (large accessibility cursors).
inline constexpr std::uint16_t k_max_cursor_dimension = 96;

/// Windows' 100 % scaling, and the range of scalings a CursorShape may report (100-1000 %).
inline constexpr std::uint16_t k_standard_dpi = 96;
inline constexpr std::uint16_t k_max_cursor_dpi = 960;

/// Host -> client: the mouse pointer's new shape, in the form Windows cursors take: a 32-bit
/// colour image plus a 1-bit AND mask. Shown as (screen AND mask) XOR colour unless
/// `has_alpha`, in which case the colour's alpha blends it and the mask is ignored.
struct CursorShape {
    static constexpr MessageType k_type = MessageType::CursorShape;

    std::uint16_t width = 0; ///< 1..k_max_cursor_dimension, as is height.
    std::uint16_t height = 0;
    std::uint16_t hotspot_x = 0; ///< Inside the image.
    std::uint16_t hotspot_y = 0;
    bool has_alpha = false;
    /// The scaling the image was drawn for (k_standard_dpi..k_max_cursor_dpi): a host at 200 %
    /// sends a twice-as-big pointer with 192, so the client can show it at its own scaling.
    std::uint16_t dpi = k_standard_dpi;
    std::vector<std::byte> color; ///< BGRA, top row first, width * height * 4 bytes.
    std::vector<std::byte> mask;  ///< Rows of ceil(width / 8) bytes, top row first, MSB first.

    bool operator==(const CursorShape&) const = default;
};

/// Host -> client: the mouse pointer was hidden or shown (e.g. while typing in some editors).
struct CursorVisibility {
    static constexpr MessageType k_type = MessageType::CursorVisibility;

    bool visible = true;

    bool operator==(const CursorVisibility&) const = default;
};

/// Client -> host, every k_stats_interval while video plays: how the stream fared since the last
/// report, so the host's log shows the laptop's side too. Counts cover the period only. Lags are
/// relative: the time since capture minus the smallest such time seen this session (the two
/// clocks are unrelated), so 0 means "as fast as the best frame so far".
/// Encoding and formatting live in protocol/stream_stats.hpp.
struct ClientStats {
    static constexpr MessageType k_type = MessageType::ClientStats;

    std::uint32_t period_ms = 0;        ///< Time this report covers.
    std::uint32_t packets_received = 0; ///< Authenticated video datagrams.
    std::uint32_t packets_lost = 0;     ///< Missing from frames that never completed.
    std::uint32_t packets_ignored = 0;  ///< Duplicate, stale or malformed.
    std::uint32_t frames_received = 0;  ///< Completely reassembled.
    std::uint32_t frames_lost = 0;      ///< Never completed (skipped by a newer frame).
    std::uint32_t frames_discarded = 0; ///< Complete but undecodable (waiting for a keyframe).
    std::uint32_t frames_decoded = 0;
    std::uint32_t frames_superseded = 0; ///< Decoded, never shown (a newer one was ready).
    std::uint32_t frames_presented = 0;
    std::uint32_t keyframe_requests = 0;
    std::uint32_t decode_avg_us = 0;
    std::uint32_t decode_max_us = 0;
    std::uint32_t present_wait_avg_us = 0; ///< Waiting for the display to take a frame.
    std::uint32_t present_wait_max_us = 0;
    std::uint32_t arrival_lag_avg_us = 0; ///< Relative lag when a frame completed.
    std::uint32_t arrival_lag_max_us = 0;
    std::uint32_t display_lag_avg_us = 0; ///< Relative lag when a frame was presented.
    std::uint32_t display_lag_max_us = 0;
    std::uint32_t round_trip_us = 0; ///< Latest control-channel ping.

    bool operator==(const ClientStats&) const = default;
};

/// Either side, when the StreamRequest asked for a shared clipboard: a piece of what was copied.
/// The item is compressed as a whole (Windows' XPRESS Huffman) and its pieces follow in order; a
/// piece with offset 0 starts a new item and abandons an unfinished one.
struct ClipboardChunk {
    static constexpr MessageType k_type = MessageType::ClipboardChunk;

    std::uint32_t transfer = 0; ///< The same for every piece of one item.
    ClipboardKind kind = ClipboardKind::Text;
    std::uint16_t width = 0; ///< Images only, else 0, as is height.
    std::uint16_t height = 0;
    std::uint32_t size = 0;        ///< Bytes of the item before compression.
    std::uint32_t packed_size = 0; ///< Bytes of the item as sent.
    std::uint32_t offset = 0;      ///< Where `data` goes in the packed item.
    std::vector<std::byte> data;   ///< 1..k_max_clipboard_chunk_size bytes.

    bool operator==(const ClipboardChunk&) const = default;
};

/// Bytes in one row of a CursorShape mask.
[[nodiscard]] constexpr std::size_t cursor_mask_stride(std::uint16_t width) noexcept {
    constexpr std::size_t k_bits_per_byte = 8;
    return (std::size_t{width} + k_bits_per_byte - 1) / k_bits_per_byte;
}

using ControlMessage = std::variant<
    StreamRequest,
    StreamStarted,
    KeyframeRequest,
    Ping,
    Pong,
    Disconnect,
    SecureAttention,
    CursorShape,
    CursorVisibility,
    ClientStats,
    ClipboardChunk,
    LockWorkstation>;

/// Serialises a message. The message must be valid (as decode_control_message would accept).
[[nodiscard]] std::vector<std::byte> encode_control_message(const ControlMessage& message);

/// Parses exactly one message; fails with ErrorKind::Protocol on anything malformed.
[[nodiscard]] Result<ControlMessage> decode_control_message(std::span<const std::byte> bytes);

} // namespace viewport::protocol

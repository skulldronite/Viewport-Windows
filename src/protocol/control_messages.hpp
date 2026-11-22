// Messages on the encrypted TCP control channel.
//
// Wire format of one message (before encryption): u16 type, then that type's payload; all
// integers little-endian. Decoding is strict: unknown types, out-of-range values and trailing
// bytes are rejected, so every decoded message is valid by construction.

#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <variant>
#include <vector>

#include "common/error.hpp"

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
    std::uint32_t bitrate_kbps = 0;

    bool operator==(const StreamRequest&) const = default;
};

/// Host -> client: the stream as actually configured.
struct StreamStarted {
    static constexpr MessageType k_type = MessageType::StreamStarted;

    Codec codec = Codec::H264;
    std::uint16_t width = 0; ///< Always even (NV12 subsampling).
    std::uint16_t height = 0;
    std::uint8_t frame_rate = 0;
    std::uint32_t bitrate_kbps = 0;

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

using ControlMessage = std::
    variant<StreamRequest, StreamStarted, KeyframeRequest, Ping, Pong, Disconnect, SecureAttention>;

/// Serialises a message. The message must be valid (as decode_control_message would accept).
[[nodiscard]] std::vector<std::byte> encode_control_message(const ControlMessage& message);

/// Parses exactly one message; fails with ErrorKind::Protocol on anything malformed.
[[nodiscard]] Result<ControlMessage> decode_control_message(std::span<const std::byte> bytes);

} // namespace viewport::protocol

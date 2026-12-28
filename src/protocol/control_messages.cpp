#include "protocol/control_messages.hpp"

#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "common/byte_io.hpp"
#include "common/error.hpp"
#include "protocol/clipboard_chunk.hpp"
#include "protocol/constants.hpp"
#include "protocol/stream_negotiation.hpp"
#include "protocol/stream_stats.hpp"

namespace viewport::protocol {

namespace {

template <typename T>
using Tag = std::type_identity<T>;

// The largest cursor (type, header fields, colour and mask) must fit one control message.
constexpr std::size_t k_cursor_header_size = 2 + (5 * sizeof(std::uint16_t)) + 1;
static_assert(
    k_cursor_header_size + (std::size_t{k_max_cursor_dimension} * k_max_cursor_dimension * 4U)
        + (cursor_mask_stride(k_max_cursor_dimension) * k_max_cursor_dimension)
    <= k_max_control_message_size
);

// --- Enum decoding (switch on the raw value, so no out-of-range enum is ever formed) ---------

[[nodiscard]] std::optional<DisconnectReason> read_reason(ByteReader& reader) noexcept {
    const auto raw = reader.read<std::uint8_t>();
    if (!raw) {
        return std::nullopt;
    }
    switch (*raw) {
        case std::to_underlying(DisconnectReason::UserRequested):
            return DisconnectReason::UserRequested;
        case std::to_underlying(DisconnectReason::HostShuttingDown):
            return DisconnectReason::HostShuttingDown;
        case std::to_underlying(DisconnectReason::ProtocolError):
            return DisconnectReason::ProtocolError;
        case std::to_underlying(DisconnectReason::Timeout):
            return DisconnectReason::Timeout;
        default:
            return std::nullopt;
    }
}

// --- Payload writers --------------------------------------------------------------------------

void write_payload(ByteWriter& writer, const StreamRequest& message) {
    write_stream_request(writer, message);
}

void write_payload(ByteWriter& writer, const StreamStarted& message) {
    write_stream_started(writer, message);
}

void write_payload(ByteWriter& /*writer*/, const KeyframeRequest& /*message*/) {}

void write_payload(ByteWriter& writer, const Ping& message) {
    writer.write(message.sequence);
    writer.write(message.sent_at_us);
}

void write_payload(ByteWriter& writer, const Pong& message) {
    writer.write(message.sequence);
    writer.write(message.ping_sent_at_us);
    writer.write(message.replied_at_us);
}

void write_payload(ByteWriter& writer, const Disconnect& message) {
    writer.write(std::to_underlying(message.reason));
}

void write_payload(ByteWriter& /*writer*/, const SecureAttention& /*message*/) {}

void write_payload(ByteWriter& /*writer*/, const LockWorkstation& /*message*/) {}

void write_payload(ByteWriter& writer, const CursorShape& message) {
    writer.write(message.width);
    writer.write(message.height);
    writer.write(message.hotspot_x);
    writer.write(message.hotspot_y);
    writer.write_bool(message.has_alpha);
    writer.write(message.dpi);
    writer.write_bytes(message.color);
    writer.write_bytes(message.mask);
}

void write_payload(ByteWriter& writer, const CursorVisibility& message) {
    writer.write_bool(message.visible);
}

void write_payload(ByteWriter& writer, const ClientStats& message) {
    write_client_stats(writer, message);
}

void write_payload(ByteWriter& writer, const ClipboardChunk& message) {
    write_clipboard_chunk(writer, message);
}

// --- Payload readers --------------------------------------------------------------------------

[[nodiscard]] std::optional<StreamRequest> read_payload(
    ByteReader& reader, Tag<StreamRequest> /*tag*/
) {
    return read_stream_request(reader);
}

[[nodiscard]] std::optional<StreamStarted> read_payload(
    ByteReader& reader, Tag<StreamStarted> /*tag*/
) {
    return read_stream_started(reader);
}

[[nodiscard]] std::optional<KeyframeRequest> read_payload(
    ByteReader& /*reader*/, Tag<KeyframeRequest> /*tag*/
) {
    return KeyframeRequest{};
}

[[nodiscard]] std::optional<Ping> read_payload(ByteReader& reader, Tag<Ping> /*tag*/) {
    const auto sequence = reader.read<std::uint32_t>();
    const auto sent_at = reader.read<std::uint64_t>();
    if (!sequence || !sent_at) {
        return std::nullopt;
    }
    return Ping{.sequence = *sequence, .sent_at_us = *sent_at};
}

[[nodiscard]] std::optional<Pong> read_payload(ByteReader& reader, Tag<Pong> /*tag*/) {
    const auto sequence = reader.read<std::uint32_t>();
    const auto ping_sent_at = reader.read<std::uint64_t>();
    const auto replied_at = reader.read<std::uint64_t>();
    if (!sequence || !ping_sent_at || !replied_at) {
        return std::nullopt;
    }
    return Pong{
        .sequence = *sequence,
        .ping_sent_at_us = *ping_sent_at,
        .replied_at_us = *replied_at,
    };
}

[[nodiscard]] std::optional<Disconnect> read_payload(ByteReader& reader, Tag<Disconnect> /*tag*/) {
    const auto reason = read_reason(reader);
    if (!reason) {
        return std::nullopt;
    }
    return Disconnect{.reason = *reason};
}

[[nodiscard]] std::optional<SecureAttention> read_payload(
    ByteReader& /*reader*/, Tag<SecureAttention> /*tag*/
) {
    return SecureAttention{};
}

[[nodiscard]] std::optional<LockWorkstation> read_payload(
    ByteReader& /*reader*/, Tag<LockWorkstation> /*tag*/
) {
    return LockWorkstation{};
}

[[nodiscard]] std::optional<CursorShape>
read_payload(ByteReader& reader, Tag<CursorShape> /*tag*/) {
    const auto width = reader.read<std::uint16_t>();
    const auto height = reader.read<std::uint16_t>();
    const auto hotspot_x = reader.read<std::uint16_t>();
    const auto hotspot_y = reader.read<std::uint16_t>();
    const auto has_alpha = reader.read_bool();
    const auto dpi = reader.read<std::uint16_t>();
    if (!width || !height || !hotspot_x || !hotspot_y || !has_alpha || !dpi) {
        return std::nullopt;
    }
    const auto fits = [](std::uint16_t side) {
        return side >= 1 && side <= k_max_cursor_dimension;
    };
    if (!fits(*width) || !fits(*height) || *hotspot_x >= *width || *hotspot_y >= *height
        || *dpi < k_standard_dpi || *dpi > k_max_cursor_dpi) {
        return std::nullopt;
    }
    const auto color = reader.read_bytes(std::size_t{*width} * *height * 4U);
    const auto mask = reader.read_bytes(cursor_mask_stride(*width) * *height);
    if (!color || !mask) {
        return std::nullopt;
    }
    return CursorShape{
        .width = *width,
        .height = *height,
        .hotspot_x = *hotspot_x,
        .hotspot_y = *hotspot_y,
        .has_alpha = *has_alpha,
        .dpi = *dpi,
        .color = {color->begin(), color->end()},
        .mask = {mask->begin(), mask->end()},
    };
}

[[nodiscard]] std::optional<CursorVisibility>
read_payload(ByteReader& reader, Tag<CursorVisibility> /*tag*/) {
    const auto visible = reader.read_bool();
    if (!visible) {
        return std::nullopt;
    }
    return CursorVisibility{.visible = *visible};
}

[[nodiscard]] std::optional<ClientStats>
read_payload(ByteReader& reader, Tag<ClientStats> /*tag*/) {
    return read_client_stats(reader);
}

[[nodiscard]] std::optional<ClipboardChunk>
read_payload(ByteReader& reader, Tag<ClipboardChunk> /*tag*/) {
    return read_clipboard_chunk(reader);
}

template <typename T>
[[nodiscard]] std::optional<ControlMessage> decode_as(ByteReader& reader) {
    auto payload = read_payload(reader, Tag<T>{});
    if (!payload) {
        return std::nullopt;
    }
    return ControlMessage{*payload};
}

[[nodiscard]] std::unexpected<Error> protocol_error(std::string message) {
    return make_unexpected(ErrorKind::Protocol, std::move(message));
}

} // namespace

std::vector<std::byte> encode_control_message(const ControlMessage& message) {
    ByteWriter writer{32};
    std::visit(
        [&writer](const auto& alternative) {
            using Message = std::remove_cvref_t<decltype(alternative)>;
            writer.write(std::to_underlying(Message::k_type));
            write_payload(writer, alternative);
        },
        message
    );
    return std::move(writer).take();
}

Result<ControlMessage> decode_control_message(std::span<const std::byte> bytes) {
    if (bytes.size() > k_max_control_message_size) {
        return protocol_error(
            std::format("control message of {} bytes is too large", bytes.size())
        );
    }

    ByteReader reader{bytes};
    const auto type = reader.read<std::uint16_t>();
    if (!type) {
        return protocol_error("control message is shorter than its header");
    }

    std::optional<ControlMessage> message;
    switch (*type) {
        case std::to_underlying(MessageType::StreamRequest):
            message = decode_as<StreamRequest>(reader);
            break;
        case std::to_underlying(MessageType::StreamStarted):
            message = decode_as<StreamStarted>(reader);
            break;
        case std::to_underlying(MessageType::KeyframeRequest):
            message = decode_as<KeyframeRequest>(reader);
            break;
        case std::to_underlying(MessageType::Ping):
            message = decode_as<Ping>(reader);
            break;
        case std::to_underlying(MessageType::Pong):
            message = decode_as<Pong>(reader);
            break;
        case std::to_underlying(MessageType::Disconnect):
            message = decode_as<Disconnect>(reader);
            break;
        case std::to_underlying(MessageType::SecureAttention):
            message = decode_as<SecureAttention>(reader);
            break;
        case std::to_underlying(MessageType::CursorShape):
            message = decode_as<CursorShape>(reader);
            break;
        case std::to_underlying(MessageType::CursorVisibility):
            message = decode_as<CursorVisibility>(reader);
            break;
        case std::to_underlying(MessageType::ClientStats):
            message = decode_as<ClientStats>(reader);
            break;
        case std::to_underlying(MessageType::ClipboardChunk):
            message = decode_as<ClipboardChunk>(reader);
            break;
        case std::to_underlying(MessageType::LockWorkstation):
            message = decode_as<LockWorkstation>(reader);
            break;
        default:
            return protocol_error(std::format("unknown control message type 0x{:04X}", *type));
    }

    if (!message) {
        return protocol_error(std::format("malformed control message of type 0x{:04X}", *type));
    }
    if (!reader.empty()) {
        return protocol_error(std::format("control message 0x{:04X} has trailing bytes", *type));
    }
    return *message;
}

} // namespace viewport::protocol

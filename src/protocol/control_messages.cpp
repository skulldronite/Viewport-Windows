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
#include "protocol/constants.hpp"
#include "protocol/stream_stats.hpp"

namespace viewport::protocol {

namespace {

// Bits of StreamRequest's decoder byte.
constexpr std::uint8_t k_decodes_h264_bit = 1U << 0U;
constexpr std::uint8_t k_decodes_hevc_bit = 1U << 1U;
constexpr std::uint8_t k_known_decoder_bits = k_decodes_h264_bit | k_decodes_hevc_bit;

template <typename T>
using Tag = std::type_identity<T>;

// The largest cursor (type, header fields, colour and mask) must fit one control message.
constexpr std::size_t k_cursor_header_size = 2 + (4 * sizeof(std::uint16_t)) + 1;
static_assert(
    k_cursor_header_size + (std::size_t{k_max_cursor_dimension} * k_max_cursor_dimension * 4U)
        + (cursor_mask_stride(k_max_cursor_dimension) * k_max_cursor_dimension)
    <= k_max_control_message_size
);

// --- Field validation -------------------------------------------------------------------------

[[nodiscard]] constexpr bool valid_dimension(std::uint16_t value) noexcept {
    return value >= k_min_stream_dimension && value <= k_max_stream_dimension;
}

[[nodiscard]] constexpr bool valid_frame_rate(std::uint8_t value) noexcept {
    return value >= k_min_frame_rate && value <= k_max_frame_rate;
}

[[nodiscard]] constexpr bool valid_bitrate(std::uint32_t value) noexcept {
    return value >= k_min_bitrate_kbps && value <= k_max_bitrate_kbps;
}

[[nodiscard]] constexpr bool supports(const StreamRequest& request, CodecPreference preference) {
    switch (preference) {
        case CodecPreference::Automatic:
            return true;
        case CodecPreference::H264:
            return request.decodes_h264;
        case CodecPreference::Hevc:
            return request.decodes_hevc;
    }
    return false;
}

// --- Enum decoding (switch on the raw value, so no out-of-range enum is ever formed) ---------

[[nodiscard]] std::optional<Codec> read_codec(ByteReader& reader) noexcept {
    const auto raw = reader.read<std::uint8_t>();
    if (!raw) {
        return std::nullopt;
    }
    switch (*raw) {
        case std::to_underlying(Codec::H264):
            return Codec::H264;
        case std::to_underlying(Codec::Hevc):
            return Codec::Hevc;
        default:
            return std::nullopt;
    }
}

[[nodiscard]] std::optional<CodecPreference> read_preference(ByteReader& reader) noexcept {
    const auto raw = reader.read<std::uint8_t>();
    if (!raw) {
        return std::nullopt;
    }
    switch (*raw) {
        case std::to_underlying(CodecPreference::Automatic):
            return CodecPreference::Automatic;
        case std::to_underlying(CodecPreference::H264):
            return CodecPreference::H264;
        case std::to_underlying(CodecPreference::Hevc):
            return CodecPreference::Hevc;
        default:
            return std::nullopt;
    }
}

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
    std::uint8_t decoders = 0;
    if (message.decodes_h264) {
        decoders |= k_decodes_h264_bit;
    }
    if (message.decodes_hevc) {
        decoders |= k_decodes_hevc_bit;
    }
    writer.write(std::to_underlying(message.preference));
    writer.write(decoders);
    writer.write(message.width);
    writer.write(message.height);
    writer.write(message.frame_rate);
    writer.write(message.bitrate_kbps);
}

void write_payload(ByteWriter& writer, const StreamStarted& message) {
    writer.write(std::to_underlying(message.codec));
    writer.write(message.width);
    writer.write(message.height);
    writer.write(message.frame_rate);
    writer.write(message.bitrate_kbps);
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

void write_payload(ByteWriter& writer, const CursorShape& message) {
    writer.write(message.width);
    writer.write(message.height);
    writer.write(message.hotspot_x);
    writer.write(message.hotspot_y);
    writer.write_bool(message.has_alpha);
    writer.write_bytes(message.color);
    writer.write_bytes(message.mask);
}

void write_payload(ByteWriter& writer, const CursorVisibility& message) {
    writer.write_bool(message.visible);
}

void write_payload(ByteWriter& writer, const ClientStats& message) {
    write_client_stats(writer, message);
}

void write_payload(ByteWriter& writer, const ClientLog& message) {
    write_client_log(writer, message);
}

// --- Payload readers --------------------------------------------------------------------------

[[nodiscard]] std::optional<StreamRequest> read_payload(
    ByteReader& reader, Tag<StreamRequest> /*tag*/
) {
    const auto preference = read_preference(reader);
    const auto decoders = reader.read<std::uint8_t>();
    const auto width = reader.read<std::uint16_t>();
    const auto height = reader.read<std::uint16_t>();
    const auto frame_rate = reader.read<std::uint8_t>();
    const auto bitrate = reader.read<std::uint32_t>();
    if (!preference || !decoders || !width || !height || !frame_rate || !bitrate) {
        return std::nullopt;
    }
    const bool only_known_bits = (*decoders | k_known_decoder_bits) == k_known_decoder_bits;
    if (*decoders == 0 || !only_known_bits) {
        return std::nullopt;
    }

    const StreamRequest request{
        .preference = *preference,
        .decodes_h264 = (*decoders & k_decodes_h264_bit) != 0,
        .decodes_hevc = (*decoders & k_decodes_hevc_bit) != 0,
        .width = *width,
        .height = *height,
        .frame_rate = *frame_rate,
        .bitrate_kbps = *bitrate,
    };
    const bool valid =
        valid_dimension(request.width) && valid_dimension(request.height)
        && valid_frame_rate(request.frame_rate)
        && (request.bitrate_kbps == k_automatic_bitrate || valid_bitrate(request.bitrate_kbps))
        && supports(request, request.preference);
    return valid ? std::optional{request} : std::nullopt;
}

[[nodiscard]] std::optional<StreamStarted> read_payload(
    ByteReader& reader, Tag<StreamStarted> /*tag*/
) {
    const auto codec = read_codec(reader);
    const auto width = reader.read<std::uint16_t>();
    const auto height = reader.read<std::uint16_t>();
    const auto frame_rate = reader.read<std::uint8_t>();
    const auto bitrate = reader.read<std::uint32_t>();
    if (!codec || !width || !height || !frame_rate || !bitrate) {
        return std::nullopt;
    }

    const StreamStarted started{
        .codec = *codec,
        .width = *width,
        .height = *height,
        .frame_rate = *frame_rate,
        .bitrate_kbps = *bitrate,
    };
    const bool even = started.width % 2 == 0 && started.height % 2 == 0;
    const bool valid = even && valid_dimension(started.width) && valid_dimension(started.height)
                       && valid_frame_rate(started.frame_rate)
                       && valid_bitrate(started.bitrate_kbps);
    return valid ? std::optional{started} : std::nullopt;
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

[[nodiscard]] std::optional<CursorShape>
read_payload(ByteReader& reader, Tag<CursorShape> /*tag*/) {
    const auto width = reader.read<std::uint16_t>();
    const auto height = reader.read<std::uint16_t>();
    const auto hotspot_x = reader.read<std::uint16_t>();
    const auto hotspot_y = reader.read<std::uint16_t>();
    const auto has_alpha = reader.read_bool();
    if (!width || !height || !hotspot_x || !hotspot_y || !has_alpha) {
        return std::nullopt;
    }
    const auto fits = [](std::uint16_t side) {
        return side >= 1 && side <= k_max_cursor_dimension;
    };
    if (!fits(*width) || !fits(*height) || *hotspot_x >= *width || *hotspot_y >= *height) {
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

[[nodiscard]] std::optional<ClientLog> read_payload(ByteReader& reader, Tag<ClientLog> /*tag*/) {
    return read_client_log(reader);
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
        case std::to_underlying(MessageType::ClientLog):
            message = decode_as<ClientLog>(reader);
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

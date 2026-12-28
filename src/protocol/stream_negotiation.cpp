#include "protocol/stream_negotiation.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>

#include "common/byte_io.hpp"
#include "protocol/constants.hpp"
#include "protocol/control_messages.hpp"

namespace viewport::protocol {

namespace {

// Bits of StreamRequest's decoder byte.
constexpr std::uint8_t k_decodes_h264_bit = 1U << 0U;
constexpr std::uint8_t k_decodes_hevc_bit = 1U << 1U;
constexpr std::uint8_t k_known_decoder_bits = k_decodes_h264_bit | k_decodes_hevc_bit;

[[nodiscard]] constexpr bool valid_dimension(std::uint16_t value) noexcept {
    return value >= k_min_stream_dimension && value <= k_max_stream_dimension;
}

[[nodiscard]] constexpr bool valid_frame_rate(std::uint8_t value) noexcept {
    return value >= k_min_frame_rate && value <= k_max_frame_rate;
}

[[nodiscard]] constexpr bool valid_bitrate(std::uint32_t value) noexcept {
    return value >= k_min_bitrate_kbps && value <= k_max_bitrate_kbps;
}

[[nodiscard]] constexpr bool valid_display_scale(std::uint16_t percent) noexcept {
    return percent == 0 || (percent >= k_min_display_scale && percent <= k_max_display_scale);
}

[[nodiscard]] constexpr bool valid_effort(std::uint8_t value) noexcept {
    return value >= k_min_encoder_effort && value <= k_max_encoder_effort;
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

// --- Text: u16 length, then that many UTF-8 bytes -------------------------------------------

/// Longer text is cut at a character boundary (not expected: the host's texts are short) rather
/// than making the message invalid.
void write_text(ByteWriter& writer, const std::string& text, std::size_t max_bytes) {
    std::size_t length = std::min(text.size(), max_bytes);
    constexpr unsigned k_continuation_mask = 0xC0U;
    constexpr unsigned k_continuation_bits = 0x80U;
    while (length > 0 && length < text.size()
           && (static_cast<unsigned char>(text.at(length)) & k_continuation_mask)
                  == k_continuation_bits) {
        --length;
    }
    writer.write(static_cast<std::uint16_t>(length));
    writer.write_bytes(std::as_bytes(std::span{text}.first(length)));
}

[[nodiscard]] std::optional<std::string> read_text(ByteReader& reader, std::size_t max_bytes) {
    const auto length = reader.read<std::uint16_t>();
    if (!length || *length > max_bytes) {
        return std::nullopt;
    }
    const auto bytes = reader.read_bytes(*length);
    if (!bytes) {
        return std::nullopt;
    }
    std::string text(bytes->size(), '\0');
    std::ranges::transform(*bytes, text.begin(), [](std::byte value) {
        return static_cast<char>(value);
    });
    return text;
}

} // namespace

void write_stream_request(ByteWriter& writer, const StreamRequest& message) {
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
    writer.write_bool(message.audio);
    writer.write(message.display_scale_percent);
    writer.write_bool(message.full_colour);
    writer.write(message.encoder_effort);
    writer.write(std::to_underlying(message.clipboard));
    writer.write_bool(message.separate_tile_icon);
    writer.write_bool(message.send_copies_at_once);
}

void write_stream_started(ByteWriter& writer, const StreamStarted& message) {
    writer.write(std::to_underlying(message.codec));
    writer.write(message.width);
    writer.write(message.height);
    writer.write(message.frame_rate);
    writer.write(message.bitrate_kbps);
    writer.write_bool(message.audio);
    writer.write_bool(message.full_colour);
    write_text(writer, message.video_problem, k_max_video_problem_bytes);
    write_text(writer, message.computer_name, k_max_computer_name_bytes);
}

std::optional<StreamRequest> read_stream_request(ByteReader& reader) {
    const auto preference = read_preference(reader);
    const auto decoders = reader.read<std::uint8_t>();
    const auto width = reader.read<std::uint16_t>();
    const auto height = reader.read<std::uint16_t>();
    const auto frame_rate = reader.read<std::uint8_t>();
    const auto bitrate = reader.read<std::uint32_t>();
    const auto audio = reader.read_bool();
    const auto scale = reader.read<std::uint16_t>();
    const auto full_colour = reader.read_bool();
    const auto effort = reader.read<std::uint8_t>();
    const auto clipboard = reader.read<std::uint8_t>();
    const auto separate_tile_icon = reader.read_bool();
    const auto at_once = reader.read_bool();
    if (!preference || !decoders || !width || !height || !frame_rate || !bitrate || !audio || !scale
        || !full_colour || !effort || !clipboard || !separate_tile_icon || !at_once
        || *clipboard > std::to_underlying(ClipboardMode::Everything)) {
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
        .audio = *audio,
        .display_scale_percent = *scale,
        .full_colour = *full_colour,
        .encoder_effort = *effort,
        .clipboard = static_cast<ClipboardMode>(*clipboard),
        .separate_tile_icon = *separate_tile_icon,
        .send_copies_at_once = *at_once,
    };
    const bool valid =
        valid_dimension(request.width) && valid_dimension(request.height)
        && valid_display_scale(request.display_scale_percent)
        && valid_effort(request.encoder_effort) && valid_frame_rate(request.frame_rate)
        && (request.bitrate_kbps == k_automatic_bitrate || valid_bitrate(request.bitrate_kbps))
        && supports(request, request.preference);
    return valid ? std::optional{request} : std::nullopt;
}

std::optional<StreamStarted> read_stream_started(ByteReader& reader) {
    const auto codec = read_codec(reader);
    const auto width = reader.read<std::uint16_t>();
    const auto height = reader.read<std::uint16_t>();
    const auto frame_rate = reader.read<std::uint8_t>();
    const auto bitrate = reader.read<std::uint32_t>();
    const auto audio = reader.read_bool();
    const auto full_colour = reader.read_bool();
    auto problem = read_text(reader, k_max_video_problem_bytes);
    auto name = read_text(reader, k_max_computer_name_bytes);
    if (!codec || !width || !height || !frame_rate || !bitrate || !audio || !full_colour || !problem
        || !name) {
        return std::nullopt;
    }

    const StreamStarted started{
        .codec = *codec,
        .width = *width,
        .height = *height,
        .frame_rate = *frame_rate,
        .bitrate_kbps = *bitrate,
        .audio = *audio,
        .video_problem = std::move(*problem),
        .full_colour = *full_colour,
        .computer_name = std::move(*name),
    };
    const bool even = started.width % 2 == 0 && started.height % 2 == 0;
    const bool valid = even && valid_dimension(started.width) && valid_dimension(started.height)
                       && valid_frame_rate(started.frame_rate)
                       && valid_bitrate(started.bitrate_kbps);
    return valid ? std::optional{started} : std::nullopt;
}

} // namespace viewport::protocol

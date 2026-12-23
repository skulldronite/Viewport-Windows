#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "common/byte_io.hpp"
#include "common/error.hpp"
#include "host/ipc/agent_messages.hpp"
#include "protocol/constants.hpp"
#include "protocol/control_messages.hpp"
#include "protocol/stream_negotiation.hpp"

namespace viewport::host::ipc {

namespace {

enum class EventType : std::uint8_t {
    Reply = 1,
    VideoFrame = 2,
    AudioPayload = 3,
    PointerChanged = 4,
};

enum class OutcomeType : std::uint8_t {
    Done = 1,
    Started = 2,
    Failed = 3,
};

// Bits of PointerChanged's flag byte.
constexpr unsigned k_has_visibility = 1U << 0U;
constexpr unsigned k_visible = 1U << 1U;
constexpr unsigned k_has_shape = 1U << 2U;
constexpr unsigned k_known_pointer_bits = k_has_visibility | k_visible | k_has_shape;

void write_outcome(ByteWriter& writer, const Done& /*outcome*/) {
    writer.write(std::to_underlying(OutcomeType::Done));
}

void write_outcome(ByteWriter& writer, const protocol::StreamStarted& outcome) {
    writer.write(std::to_underlying(OutcomeType::Started));
    protocol::write_stream_started(writer, outcome);
}

void write_outcome(ByteWriter& writer, const Failure& outcome) {
    writer.write(std::to_underlying(OutcomeType::Failed));
    writer.write(std::to_underlying(outcome.kind));
    writer.write(outcome.native_code);
    const std::size_t length = std::min(outcome.message.size(), k_max_failure_text_bytes);
    writer.write(static_cast<std::uint16_t>(length));
    writer.write_bytes(std::as_bytes(std::span{outcome.message}.first(length)));
}

void write_event(ByteWriter& writer, const Reply& event) {
    writer.write(std::to_underlying(EventType::Reply));
    writer.write(event.request_id);
    std::visit([&writer](const auto& outcome) { write_outcome(writer, outcome); }, event.outcome);
}

void write_event(ByteWriter& writer, const VideoFrame& event) {
    writer.write(std::to_underlying(EventType::VideoFrame));
    writer.write(event.info.frame_number);
    writer.write(event.info.capture_time_us);
    writer.write(event.info.encode_duration_us);
    writer.write_bool(event.info.keyframe);
    writer.write_bytes(event.data);
}

void write_event(ByteWriter& writer, const AudioPayload& event) {
    writer.write(std::to_underlying(EventType::AudioPayload));
    writer.write_bytes(event.data);
}

void write_event(ByteWriter& writer, const PointerChanged& event) {
    const PointerUpdate& update = event.update;
    unsigned flags = 0;
    if (update.visible) {
        flags |= k_has_visibility;
        if (*update.visible) {
            flags |= k_visible;
        }
    }
    if (update.shape) {
        flags |= k_has_shape;
    }
    writer.write(std::to_underlying(EventType::PointerChanged));
    writer.write(static_cast<std::uint8_t>(flags));
    if (update.shape) {
        // The shape travels in its control message form, which already validates it.
        writer.write_bytes(protocol::encode_control_message(*update.shape));
    }
}

[[nodiscard]] std::optional<Failure> read_failure(ByteReader& reader) {
    const auto kind = reader.read<std::uint8_t>();
    const auto native_code = reader.read<std::int64_t>();
    const auto length = reader.read<std::uint16_t>();
    if (!kind || !native_code || !length || *kind > std::to_underlying(ErrorKind::Refused)
        || *length > k_max_failure_text_bytes) {
        return std::nullopt;
    }
    const auto text = reader.read_bytes(*length);
    if (!text) {
        return std::nullopt;
    }
    Failure failure{
        .kind = static_cast<ErrorKind>(*kind),
        .native_code = *native_code,
        .message = std::string(text->size(), '\0'),
    };
    std::ranges::transform(*text, failure.message.begin(), [](std::byte value) {
        return static_cast<char>(value);
    });
    return failure;
}

[[nodiscard]] std::optional<AgentEvent> read_reply(ByteReader& reader) {
    const auto request_id = reader.read<std::uint32_t>();
    const auto type = reader.read<std::uint8_t>();
    if (!request_id || !type) {
        return std::nullopt;
    }
    Reply reply{.request_id = *request_id, .outcome = Done{}};
    if (*type == std::to_underlying(OutcomeType::Started)) {
        auto stream = protocol::read_stream_started(reader);
        if (!stream) {
            return std::nullopt;
        }
        reply.outcome = std::move(*stream);
    } else if (*type == std::to_underlying(OutcomeType::Failed)) {
        auto failure = read_failure(reader);
        if (!failure) {
            return std::nullopt;
        }
        reply.outcome = std::move(*failure);
    } else if (*type != std::to_underlying(OutcomeType::Done)) {
        return std::nullopt;
    }
    return reply;
}

[[nodiscard]] std::optional<AgentEvent> read_video_frame(ByteReader& reader) {
    const auto frame_number = reader.read<std::uint32_t>();
    const auto capture_time = reader.read<std::uint64_t>();
    const auto encode_duration = reader.read<std::uint32_t>();
    const auto keyframe = reader.read_bool();
    if (!frame_number || !capture_time || !encode_duration || !keyframe) {
        return std::nullopt;
    }
    const auto data = reader.read_remaining();
    if (data.empty() || data.size() > protocol::k_max_frame_size) {
        return std::nullopt;
    }
    return VideoFrame{
        .info =
            {
                .frame_number = *frame_number,
                .capture_time_us = *capture_time,
                .encode_duration_us = *encode_duration,
                .keyframe = *keyframe,
            },
        .data = data,
    };
}

[[nodiscard]] std::optional<AgentEvent> read_audio(ByteReader& reader) {
    const auto data = reader.read_remaining();
    if (data.empty() || data.size() > protocol::k_max_datagram_size) {
        return std::nullopt;
    }
    return AudioPayload{.data = data};
}

[[nodiscard]] std::optional<AgentEvent> read_pointer(ByteReader& reader) {
    const auto byte = reader.read<std::uint8_t>();
    if (!byte || (unsigned{*byte} | k_known_pointer_bits) != k_known_pointer_bits) {
        return std::nullopt;
    }
    const unsigned flags = *byte;
    const bool has_visibility = (flags & k_has_visibility) != 0;
    const bool visible = (flags & k_visible) != 0;
    if (visible && !has_visibility) {
        return std::nullopt;
    }
    PointerChanged changed;
    if (has_visibility) {
        changed.update.visible = visible;
    }
    if ((flags & k_has_shape) != 0) {
        auto message = protocol::decode_control_message(reader.read_remaining());
        if (!message) {
            return std::nullopt;
        }
        auto* const shape = std::get_if<protocol::CursorShape>(&*message);
        if (shape == nullptr) {
            return std::nullopt;
        }
        changed.update.shape = std::move(*shape);
    }
    if (changed.update.empty()) {
        return std::nullopt;
    }
    return changed;
}

[[nodiscard]] std::optional<AgentEvent> read_event(ByteReader& reader) {
    const auto type = reader.read<std::uint8_t>();
    if (!type) {
        return std::nullopt;
    }
    switch (*type) {
        case std::to_underlying(EventType::Reply):
            return read_reply(reader);
        case std::to_underlying(EventType::VideoFrame):
            return read_video_frame(reader);
        case std::to_underlying(EventType::AudioPayload):
            return read_audio(reader);
        case std::to_underlying(EventType::PointerChanged):
            return read_pointer(reader);
        default:
            return std::nullopt;
    }
}

} // namespace

std::vector<std::byte> encode_event(const AgentEvent& event) {
    // Room for a frame and its header at once: this runs for every video frame.
    const auto* const frame = std::get_if<VideoFrame>(&event);
    ByteWriter writer{frame != nullptr ? frame->data.size() + 32U : 32U};
    std::visit([&writer](const auto& alternative) { write_event(writer, alternative); }, event);
    return std::move(writer).take();
}

Result<AgentEvent> decode_event(std::span<const std::byte> bytes) {
    if (bytes.size() > k_max_message_size) {
        return make_unexpected(ErrorKind::Protocol, "agent event is too large");
    }
    ByteReader reader{bytes};
    auto event = read_event(reader);
    if (!event || !reader.empty()) {
        return make_unexpected(ErrorKind::Protocol, "malformed agent event");
    }
    return std::move(*event);
}

} // namespace viewport::host::ipc

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <variant>
#include <vector>

#include "common/byte_io.hpp"
#include "common/error.hpp"
#include "host/ipc/agent_messages.hpp"
#include "protocol/input_events.hpp"
#include "protocol/stream_negotiation.hpp"

namespace viewport::host::ipc {

namespace {

enum class CommandType : std::uint8_t {
    StartVideo = 1,
    StopVideo = 2,
    RequestKeyframe = 3,
    StartAudio = 4,
    StopAudio = 5,
    ApplyInput = 6,
    ReleaseInput = 7,
};

void write_type(ByteWriter& writer, CommandType type) {
    writer.write(std::to_underlying(type));
}

void write_command(ByteWriter& writer, const StartVideo& command) {
    write_type(writer, CommandType::StartVideo);
    writer.write(command.request_id);
    writer.write(command.source.width);
    writer.write(command.source.height);
    protocol::write_stream_request(writer, command.request);
}

void write_command(ByteWriter& writer, const StopVideo& command) {
    write_type(writer, CommandType::StopVideo);
    writer.write(command.request_id);
}

void write_command(ByteWriter& writer, const RequestKeyframe& /*command*/) {
    write_type(writer, CommandType::RequestKeyframe);
}

void write_command(ByteWriter& writer, const StartAudio& command) {
    write_type(writer, CommandType::StartAudio);
    writer.write(command.request_id);
}

void write_command(ByteWriter& writer, const StopAudio& command) {
    write_type(writer, CommandType::StopAudio);
    writer.write(command.request_id);
}

void write_command(ByteWriter& writer, const ApplyInput& command) {
    write_type(writer, CommandType::ApplyInput);
    writer.write(static_cast<std::uint16_t>(command.events.size()));
    for (const protocol::InputEvent& event : command.events) {
        protocol::encode_input_event(writer, event);
    }
}

void write_command(ByteWriter& writer, const ReleaseInput& /*command*/) {
    write_type(writer, CommandType::ReleaseInput);
}

[[nodiscard]] std::optional<AgentCommand> read_start_video(ByteReader& reader) {
    const auto request_id = reader.read<std::uint32_t>();
    const auto width = reader.read<std::uint16_t>();
    const auto height = reader.read<std::uint16_t>();
    const auto request = protocol::read_stream_request(reader);
    if (!request_id || !width || !height || !request || *width == 0 || *height == 0) {
        return std::nullopt;
    }
    return StartVideo{
        .request_id = *request_id,
        .request = *request,
        .source = {.width = *width, .height = *height},
    };
}

/// A command whose whole payload is its request id.
template <typename Command>
[[nodiscard]] std::optional<AgentCommand> read_numbered(ByteReader& reader) {
    const auto request_id = reader.read<std::uint32_t>();
    if (!request_id) {
        return std::nullopt;
    }
    return Command{.request_id = *request_id};
}

[[nodiscard]] std::optional<AgentCommand> read_apply_input(ByteReader& reader) {
    const auto count = reader.read<std::uint16_t>();
    if (!count || *count == 0 || *count > k_max_input_events) {
        return std::nullopt;
    }
    ApplyInput command;
    command.events.reserve(*count);
    for (std::uint16_t index = 0; index < *count; ++index) {
        const auto event = protocol::decode_input_event(reader);
        if (!event) {
            return std::nullopt;
        }
        command.events.push_back(*event);
    }
    return command;
}

[[nodiscard]] std::optional<AgentCommand> read_command(ByteReader& reader) {
    const auto type = reader.read<std::uint8_t>();
    if (!type) {
        return std::nullopt;
    }
    switch (*type) {
        case std::to_underlying(CommandType::StartVideo):
            return read_start_video(reader);
        case std::to_underlying(CommandType::StopVideo):
            return read_numbered<StopVideo>(reader);
        case std::to_underlying(CommandType::RequestKeyframe):
            return RequestKeyframe{};
        case std::to_underlying(CommandType::StartAudio):
            return read_numbered<StartAudio>(reader);
        case std::to_underlying(CommandType::StopAudio):
            return read_numbered<StopAudio>(reader);
        case std::to_underlying(CommandType::ApplyInput):
            return read_apply_input(reader);
        case std::to_underlying(CommandType::ReleaseInput):
            return ReleaseInput{};
        default:
            return std::nullopt;
    }
}

} // namespace

std::vector<std::byte> encode_command(const AgentCommand& command) {
    ByteWriter writer;
    std::visit([&writer](const auto& alternative) { write_command(writer, alternative); }, command);
    return std::move(writer).take();
}

Result<AgentCommand> decode_command(std::span<const std::byte> bytes) {
    ByteReader reader{bytes};
    auto command = read_command(reader);
    if (!command || !reader.empty()) {
        return make_unexpected(ErrorKind::Protocol, "malformed agent command");
    }
    return std::move(*command);
}

} // namespace viewport::host::ipc

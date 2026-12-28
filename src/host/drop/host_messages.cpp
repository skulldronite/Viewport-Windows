#include "host/drop/host_messages.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "common/byte_io.hpp"

namespace viewport::host::drop {

namespace {

enum class Kind : std::uint8_t {
    Status = 1,
    Rows = 2,
};

constexpr auto k_last_state = static_cast<std::uint8_t>(TileState::Failed);

void write_key(ByteWriter& writer, const LogKey& key) {
    writer.write(key.sending);
    writer.write(key.node);
}

[[nodiscard]] std::optional<LogKey> read_key(ByteReader& reader) {
    const auto sending = reader.read<std::uint32_t>();
    const auto node = reader.read<std::uint32_t>();
    if (!sending || !node) {
        return std::nullopt;
    }
    return LogKey{.sending = *sending, .node = *node};
}

[[nodiscard]] std::optional<TileState> read_state(ByteReader& reader) {
    const auto state = reader.read<std::uint8_t>();
    if (!state || *state > k_last_state) {
        return std::nullopt;
    }
    return static_cast<TileState>(*state);
}

[[nodiscard]] std::optional<LogRow> read_row(ByteReader& reader) {
    const auto key = read_key(reader);
    const auto folder = reader.read_bool();
    const auto sized = reader.read_bool();
    const auto size = reader.read<std::uint64_t>();
    const auto files = reader.read<std::uint32_t>();
    const auto time = reader.read<std::uint64_t>();
    const auto state = read_state(reader);
    const auto length = reader.read<std::uint16_t>();
    if (!key || !folder || !sized || !size || !files || !time || !state || !length) {
        return std::nullopt;
    }
    LogRow row{
        .key = *key,
        .folder = *folder,
        .sized = *sized,
        .size = *size,
        .files = *files,
        .time = *time,
        .state = *state,
        .name = {},
    };
    row.name.reserve(*length);
    for (std::uint16_t index = 0; index < *length; ++index) {
        const auto unit = reader.read<std::uint16_t>();
        if (!unit) {
            return std::nullopt;
        }
        row.name.push_back(static_cast<wchar_t>(*unit));
    }
    return row;
}

[[nodiscard]] std::optional<TileStatus> read_status(ByteReader& reader) {
    const auto ticket = reader.read<std::uint32_t>();
    const auto state = read_state(reader);
    const auto done = reader.read<std::uint64_t>();
    const auto total = reader.read<std::uint64_t>();
    if (!ticket || !state || !done || !total) {
        return std::nullopt;
    }
    return TileStatus{.ticket = *ticket, .state = *state, .done = *done, .total = *total};
}

[[nodiscard]] std::optional<LogRows> read_log(ByteReader& reader) {
    const auto folder = read_key(reader);
    const auto count = reader.read<std::uint32_t>();
    if (!folder || !count) {
        return std::nullopt;
    }
    LogRows log{.folder = *folder, .rows = {}};
    for (std::uint32_t index = 0; index < *count; ++index) {
        auto row = read_row(reader);
        if (!row) {
            return std::nullopt;
        }
        log.rows.push_back(std::move(*row));
    }
    return log;
}

} // namespace

std::vector<std::byte> write_status(const TileStatus& status) {
    ByteWriter writer;
    writer.write(std::to_underlying(Kind::Status));
    writer.write(status.ticket);
    writer.write(std::to_underlying(status.state));
    writer.write(status.done);
    writer.write(status.total);
    return std::move(writer).take();
}

std::vector<std::byte> write_rows(const LogRows& log) {
    ByteWriter writer;
    writer.write(std::to_underlying(Kind::Rows));
    write_key(writer, log.folder);
    writer.write(static_cast<std::uint32_t>(log.rows.size()));
    for (const LogRow& row : log.rows) {
        write_key(writer, row.key);
        writer.write_bool(row.folder);
        writer.write_bool(row.sized);
        writer.write(row.size);
        writer.write(row.files);
        writer.write(row.time);
        writer.write(std::to_underlying(row.state));
        writer.write(static_cast<std::uint16_t>(row.name.size()));
        for (const wchar_t unit : row.name) {
            writer.write(static_cast<std::uint16_t>(unit));
        }
    }
    return std::move(writer).take();
}

HostMessage read_host_message(std::span<const std::byte> message) {
    ByteReader reader{message};
    const auto kind = reader.read<std::uint8_t>();
    HostMessage read;
    if (kind == std::to_underlying(Kind::Status)) {
        read.status = read_status(reader);
    } else if (kind == std::to_underlying(Kind::Rows)) {
        read.log = read_log(reader);
    }
    if (reader.remaining() != 0) {
        return {};
    }
    return read;
}

} // namespace viewport::host::drop

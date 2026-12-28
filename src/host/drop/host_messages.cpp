#include "host/drop/host_messages.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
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
    Restore = 3,
    Front = 4,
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

void write_text(ByteWriter& writer, const std::wstring& text) {
    writer.write(static_cast<std::uint16_t>(text.size()));
    for (const wchar_t unit : text) {
        writer.write(static_cast<std::uint16_t>(unit));
    }
}

[[nodiscard]] std::optional<std::wstring> read_text(ByteReader& reader) {
    const auto length = reader.read<std::uint16_t>();
    if (!length) {
        return std::nullopt;
    }
    std::wstring text;
    text.reserve(*length);
    for (std::uint16_t index = 0; index < *length; ++index) {
        const auto unit = reader.read<std::uint16_t>();
        if (!unit) {
            return std::nullopt;
        }
        text.push_back(static_cast<wchar_t>(*unit));
    }
    return text;
}

void write_paths(ByteWriter& writer, const std::vector<std::filesystem::path>& paths) {
    writer.write(static_cast<std::uint32_t>(paths.size()));
    for (const auto& path : paths) {
        write_text(writer, path.native());
    }
}

[[nodiscard]] std::optional<std::vector<std::filesystem::path>> read_paths(ByteReader& reader) {
    const auto count = reader.read<std::uint32_t>();
    if (!count) {
        return std::nullopt;
    }
    std::vector<std::filesystem::path> paths;
    for (std::uint32_t index = 0; index < *count; ++index) {
        auto text = read_text(reader);
        if (!text) {
            return std::nullopt;
        }
        paths.emplace_back(std::move(*text));
    }
    return paths;
}

[[nodiscard]] std::optional<PendingSend> read_pending(ByteReader& reader) {
    const auto ticket = reader.read<std::uint32_t>();
    const auto listed = reader.read_bool();
    const auto done = reader.read<std::uint64_t>();
    const auto total = reader.read<std::uint64_t>();
    auto paths = read_paths(reader);
    if (!ticket || !listed || !done || !total || !paths) {
        return std::nullopt;
    }
    return PendingSend{
        .ticket = *ticket,
        .listed = *listed,
        .done = *done,
        .total = *total,
        .paths = std::move(*paths),
    };
}

[[nodiscard]] std::optional<Restore> read_restore(ByteReader& reader) {
    const auto last_ticket = reader.read<std::uint32_t>();
    const auto front = reader.read_bool();
    auto list = read_paths(reader);
    const auto count = reader.read<std::uint32_t>();
    if (!last_ticket || !front || !list || !count) {
        return std::nullopt;
    }
    Restore restore{
        .last_ticket = *last_ticket,
        .front = *front,
        .list = std::move(*list),
        .sendings = {},
    };
    for (std::uint32_t index = 0; index < *count; ++index) {
        auto pending = read_pending(reader);
        if (!pending) {
            return std::nullopt;
        }
        restore.sendings.push_back(std::move(*pending));
    }
    return restore;
}

[[nodiscard]] std::optional<LogRow> read_row(ByteReader& reader) {
    const auto key = read_key(reader);
    const auto folder = reader.read_bool();
    const auto sized = reader.read_bool();
    const auto size = reader.read<std::uint64_t>();
    const auto files = reader.read<std::uint32_t>();
    const auto time = reader.read<std::uint64_t>();
    const auto state = read_state(reader);
    auto name = read_text(reader);
    if (!key || !folder || !sized || !size || !files || !time || !state || !name) {
        return std::nullopt;
    }
    return LogRow{
        .key = *key,
        .folder = *folder,
        .sized = *sized,
        .size = *size,
        .files = *files,
        .time = *time,
        .state = *state,
        .name = std::move(*name),
    };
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
        write_text(writer, row.name);
    }
    return std::move(writer).take();
}

std::vector<std::byte> write_restore(const Restore& restore) {
    ByteWriter writer;
    writer.write(std::to_underlying(Kind::Restore));
    writer.write(restore.last_ticket);
    writer.write_bool(restore.front);
    write_paths(writer, restore.list);
    writer.write(static_cast<std::uint32_t>(restore.sendings.size()));
    for (const PendingSend& pending : restore.sendings) {
        writer.write(pending.ticket);
        writer.write_bool(pending.listed);
        writer.write(pending.done);
        writer.write(pending.total);
        write_paths(writer, pending.paths);
    }
    return std::move(writer).take();
}

std::vector<std::byte> write_front() {
    ByteWriter writer;
    writer.write(std::to_underlying(Kind::Front));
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
    } else if (kind == std::to_underlying(Kind::Restore)) {
        read.restore = read_restore(reader);
    } else if (kind == std::to_underlying(Kind::Front)) {
        read.front = true;
    }
    if (reader.remaining() != 0) {
        return {};
    }
    return read;
}

} // namespace viewport::host::drop

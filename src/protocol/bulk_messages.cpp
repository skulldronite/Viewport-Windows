#include "protocol/bulk_messages.hpp"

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
#include "protocol/offered_path.hpp"

namespace viewport::protocol {

namespace {

constexpr std::uint8_t k_offer_type = 1;
constexpr std::uint8_t k_fetch_type = 2;
constexpr std::uint8_t k_data_type = 3;
constexpr std::uint8_t k_drop_type = 4;
// 5 is a part of a large message (bulk_parts.cpp).
constexpr std::uint8_t k_ended_type = 6;
constexpr std::uint8_t k_all_formats = (1U << k_clipboard_format_count) - 1U;

void write_offer(ByteWriter& writer, const ClipboardOffer& offer) {
    writer.write(offer.id);
    writer.write(offer.formats);
    writer.write(static_cast<std::uint32_t>(offer.files.size()));
    for (const OfferedFile& file : offer.files) {
        writer.write(static_cast<std::uint16_t>(file.path.size()));
        writer.write_bytes(std::as_bytes(std::span{file.path}));
        writer.write(file.size);
        writer.write(file.modified);
        writer.write_bool(file.directory);
    }
}

void write(ByteWriter& writer, const ClipboardOffer& offer) {
    writer.write(k_offer_type);
    write_offer(writer, offer);
}

void write(ByteWriter& writer, const DropOffer& drop) {
    writer.write(k_drop_type);
    writer.write(drop.x);
    writer.write(drop.y);
    write_offer(writer, drop.offer);
}

void write(ByteWriter& writer, const DropEnded& ended) {
    writer.write(k_ended_type);
    writer.write(ended.offer);
    writer.write(std::to_underlying(ended.outcome));
}

void write(ByteWriter& writer, const ClipboardFetch& fetch) {
    writer.write(k_fetch_type);
    writer.write(fetch.request);
    writer.write(fetch.offer);
    writer.write(std::to_underlying(fetch.kind));
    writer.write(fetch.index);
    writer.write(fetch.offset);
    writer.write(fetch.length);
}

void write(ByteWriter& writer, const ClipboardData& data) {
    writer.write(k_data_type);
    writer.write(data.request);
    writer.write(std::to_underlying(data.status));
    writer.write(data.total);
    writer.write(static_cast<std::uint32_t>(data.bytes.size()));
    writer.write_bytes(data.bytes);
}

[[nodiscard]] std::optional<OfferedFile> read_file(ByteReader& reader) {
    const auto length = reader.read<std::uint16_t>();
    if (!length) {
        return std::nullopt;
    }
    const auto name = reader.read_bytes(*length);
    const auto size = reader.read<std::uint64_t>();
    const auto modified = reader.read<std::uint64_t>();
    const auto directory = reader.read_bool();
    if (!name || !size || !modified || !directory || (*directory && *size != 0)) {
        return std::nullopt;
    }
    OfferedFile file{.path = {}, .size = *size, .modified = *modified, .directory = *directory};
    file.path.reserve(name->size());
    for (const std::byte byte : *name) {
        file.path.push_back(static_cast<char>(byte));
    }
    if (!is_safe_offered_path(file.path)) {
        return std::nullopt;
    }
    return file;
}

[[nodiscard]] std::optional<ClipboardOffer> read_offer(ByteReader& reader) {
    const auto id = reader.read<std::uint32_t>();
    const auto formats = reader.read<std::uint8_t>();
    const auto count = reader.read<std::uint32_t>();
    if (!id || !formats || !count || *formats > k_all_formats || *count > k_max_offered_files
        || (*formats != 0 && *count != 0)) {
        return std::nullopt;
    }
    ClipboardOffer offer{.id = *id, .formats = *formats, .files = {}};
    for (std::uint32_t index = 0; index < *count; ++index) {
        auto file = read_file(reader); // grows with what arrived, not with what was announced
        if (!file) {
            return std::nullopt;
        }
        offer.files.push_back(std::move(*file));
    }
    return offer;
}

[[nodiscard]] std::optional<BulkMessage> read_drop(ByteReader& reader) {
    const auto x = reader.read<std::uint16_t>();
    const auto y = reader.read<std::uint16_t>();
    auto offer = read_offer(reader);
    if (!x || !y || !offer || offer->formats != 0 || (offer->id & k_drop_offer_bit) == 0
        || offer->files.empty()) {
        return std::nullopt;
    }
    return DropOffer{.x = *x, .y = *y, .offer = std::move(*offer)};
}

[[nodiscard]] std::optional<BulkMessage> read_fetch(ByteReader& reader) {
    const auto request = reader.read<std::uint32_t>();
    const auto offer = reader.read<std::uint32_t>();
    const auto kind = reader.read<std::uint8_t>();
    const auto index = reader.read<std::uint32_t>();
    const auto offset = reader.read<std::uint64_t>();
    const auto length = reader.read<std::uint32_t>();
    if (!request || !offer || !kind || !index || !offset || !length || *length == 0
        || *length > k_max_bulk_read) {
        return std::nullopt;
    }
    const bool format = *kind == std::to_underlying(FetchKind::Format);
    if (!format && *kind != std::to_underlying(FetchKind::File)) {
        return std::nullopt;
    }
    if (format && *index >= k_clipboard_format_count) {
        return std::nullopt;
    }
    return ClipboardFetch{
        .request = *request,
        .offer = *offer,
        .kind = format ? FetchKind::Format : FetchKind::File,
        .index = *index,
        .offset = *offset,
        .length = *length,
    };
}

[[nodiscard]] std::optional<BulkMessage> read_ended(ByteReader& reader) {
    const auto offer = reader.read<std::uint32_t>();
    const auto outcome = reader.read<std::uint8_t>();
    if (!offer || !outcome || (*offer & k_drop_offer_bit) == 0
        || *outcome > std::to_underlying(DropOutcome::Failed)) {
        return std::nullopt;
    }
    return DropEnded{.offer = *offer, .outcome = static_cast<DropOutcome>(*outcome)};
}

[[nodiscard]] std::optional<FetchStatus> to_status(std::uint8_t raw) noexcept {
    switch (raw) {
        case std::to_underlying(FetchStatus::Ok):
            return FetchStatus::Ok;
        case std::to_underlying(FetchStatus::Gone):
            return FetchStatus::Gone;
        case std::to_underlying(FetchStatus::Failed):
            return FetchStatus::Failed;
        case std::to_underlying(FetchStatus::Cancelled):
            return FetchStatus::Cancelled;
        default:
            return std::nullopt;
    }
}

[[nodiscard]] std::optional<BulkMessage> read_data(ByteReader& reader) {
    const auto request = reader.read<std::uint32_t>();
    const auto raw = reader.read<std::uint8_t>();
    const auto total = reader.read<std::uint64_t>();
    const auto length = reader.read<std::uint32_t>();
    if (!request || !raw || !total || !length || *length > k_max_bulk_read) {
        return std::nullopt;
    }
    const auto status = to_status(*raw);
    const auto bytes = reader.read_bytes(*length);
    if (!status || !bytes) {
        return std::nullopt;
    }
    return ClipboardData{
        .request = *request,
        .status = *status,
        .total = *total,
        .bytes = {bytes->begin(), bytes->end()},
    };
}

} // namespace

std::vector<std::byte> encode_bulk_message(const BulkMessage& message) {
    ByteWriter writer;
    std::visit([&writer](const auto& alternative) { write(writer, alternative); }, message);
    return std::move(writer).take();
}

Result<BulkMessage> decode_bulk_message(std::span<const std::byte> bytes) {
    ByteReader reader{bytes};
    const auto type = reader.read<std::uint8_t>();
    std::optional<BulkMessage> message;
    if (bytes.size() <= k_max_bulk_message_size && type) {
        if (*type == k_offer_type) {
            if (auto offer = read_offer(reader)) {
                message = std::move(*offer);
            }
        } else if (*type == k_fetch_type) {
            message = read_fetch(reader);
        } else if (*type == k_data_type) {
            message = read_data(reader);
        } else if (*type == k_ended_type) {
            message = read_ended(reader);
        } else if (*type == k_drop_type) {
            message = read_drop(reader);
        }
    }
    if (!message || !reader.empty()) {
        return make_unexpected(ErrorKind::Protocol, "malformed bulk message");
    }
    return std::move(*message);
}

} // namespace viewport::protocol

#include "protocol/bulk_parts.hpp"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "common/error.hpp"
#include "protocol/bulk_messages.hpp"

namespace viewport::protocol {

namespace {

/// After the message types of bulk_messages.cpp.
constexpr std::byte k_part_type{5};
constexpr std::size_t k_part_header = 2;

} // namespace

std::vector<std::vector<std::byte>> split_bulk_message(std::span<const std::byte> message) {
    if (message.size() <= k_bulk_part_size) {
        return {{message.begin(), message.end()}};
    }
    std::vector<std::vector<std::byte>> parts;
    while (!message.empty()) {
        const auto piece = message.first(std::min(message.size(), k_bulk_part_size));
        message = message.subspan(piece.size());
        std::vector<std::byte> part{k_part_type, std::byte{message.empty()}};
        part.insert(part.end(), piece.begin(), piece.end());
        parts.push_back(std::move(part));
    }
    return parts;
}

Result<std::optional<std::vector<std::byte>>> BulkAssembler::take(std::vector<std::byte> frame) {
    if (frame.empty() || frame.front() != k_part_type) {
        return std::optional{std::move(frame)};
    }
    if (frame.size() <= k_part_header || frame.at(1) > std::byte{1}
        || frame.size() - k_part_header > k_max_bulk_message_size - m_whole.size()) {
        return make_unexpected(ErrorKind::Protocol, "malformed part of a bulk message");
    }
    const bool last = frame.at(1) == std::byte{1};
    const auto payload = std::span{frame}.subspan(k_part_header);
    m_whole.insert(m_whole.end(), payload.begin(), payload.end());
    if (!last) {
        return std::optional<std::vector<std::byte>>{};
    }
    return std::optional{std::exchange(m_whole, {})};
}

} // namespace viewport::protocol

// Periodic stream statistics: the ClientStats message's wire form and the log line both programs
// write for it.
//
// Wire format: every field of ClientStats as a u32, in declaration order (80 bytes).

#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

#include "common/byte_io.hpp"
#include "protocol/control_messages.hpp"

namespace viewport::protocol {

/// How often the client reports, and the host logs its own side.
inline constexpr std::chrono::seconds k_stats_interval{5};

/// Encoded size of a ClientStats payload (without the message type).
inline constexpr std::size_t k_client_stats_size = 20 * sizeof(std::uint32_t);

void write_client_stats(ByteWriter& writer, const ClientStats& stats);

/// std::nullopt if the payload is too short.
[[nodiscard]] std::optional<ClientStats> read_client_stats(ByteReader& reader) noexcept;

/// One human-readable line, e.g. for the log.
[[nodiscard]] std::string describe(const ClientStats& stats);

/// Microseconds as milliseconds with one decimal ("12.3").
[[nodiscard]] std::string format_milliseconds(std::uint64_t microseconds);

} // namespace viewport::protocol

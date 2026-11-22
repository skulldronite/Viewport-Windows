#include "protocol/stream_stats.hpp"

#include <array>
#include <cstdint>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "common/byte_io.hpp"
#include "protocol/control_messages.hpp"

namespace viewport::protocol {

namespace {

/// Every ClientStats field, in wire order.
constexpr std::array k_fields{
    &ClientStats::period_ms,           &ClientStats::packets_received,
    &ClientStats::packets_lost,        &ClientStats::packets_ignored,
    &ClientStats::frames_received,     &ClientStats::frames_lost,
    &ClientStats::frames_discarded,    &ClientStats::frames_decoded,
    &ClientStats::frames_superseded,   &ClientStats::frames_presented,
    &ClientStats::keyframe_requests,   &ClientStats::decode_avg_us,
    &ClientStats::decode_max_us,       &ClientStats::present_wait_avg_us,
    &ClientStats::present_wait_max_us, &ClientStats::arrival_lag_avg_us,
    &ClientStats::arrival_lag_max_us,  &ClientStats::display_lag_avg_us,
    &ClientStats::display_lag_max_us,  &ClientStats::round_trip_us,
};
static_assert(k_fields.size() * sizeof(std::uint32_t) == k_client_stats_size);
static_assert(sizeof(ClientStats) == k_client_stats_size, "a ClientStats field is not on the wire");

[[nodiscard]] constexpr bool printable(char character) noexcept {
    constexpr char k_first = ' ';
    constexpr char k_last = '~';
    return character >= k_first && character <= k_last;
}

} // namespace

void write_client_log(ByteWriter& writer, const ClientLog& log) {
    writer.write(static_cast<std::uint16_t>(log.text.size()));
    writer.write_bytes(std::as_bytes(std::span{log.text}));
}

std::optional<ClientLog> read_client_log(ByteReader& reader) {
    const auto length = reader.read<std::uint16_t>();
    if (!length || *length == 0 || *length > k_max_client_log_size) {
        return std::nullopt;
    }
    const auto bytes = reader.read_bytes(*length);
    if (!bytes) {
        return std::nullopt;
    }
    ClientLog log;
    log.text.reserve(bytes->size());
    for (const std::byte byte : *bytes) {
        const auto character = static_cast<char>(byte);
        if (!printable(character)) {
            return std::nullopt;
        }
        log.text.push_back(character);
    }
    return log;
}

ClientLog make_client_log(std::string_view text) {
    ClientLog log;
    const std::string_view kept = text.substr(0, k_max_client_log_size);
    log.text.reserve(kept.size());
    for (const char character : kept) {
        log.text.push_back(printable(character) ? character : '?');
    }
    if (log.text.empty()) {
        log.text = "-";
    }
    return log;
}

void write_client_stats(ByteWriter& writer, const ClientStats& stats) {
    for (const auto field : k_fields) {
        writer.write(stats.*field);
    }
}

std::optional<ClientStats> read_client_stats(ByteReader& reader) noexcept {
    if (reader.remaining() < k_client_stats_size) {
        return std::nullopt;
    }
    ClientStats stats;
    for (const auto field : k_fields) {
        stats.*field = reader.read<std::uint32_t>().value_or(0); // length checked above
    }
    return stats;
}

std::string format_milliseconds(std::uint64_t microseconds) {
    constexpr std::uint64_t k_per_ms = 1000;
    constexpr std::uint64_t k_per_tenth = 100;
    return std::format("{}.{}", microseconds / k_per_ms, (microseconds % k_per_ms) / k_per_tenth);
}

std::string describe(const ClientStats& stats) {
    return std::format(
        "{} ms: packets {} (lost {}, ignored {}); frames received {}, lost {}, discarded {}, "
        "decoded {}, superseded {}, shown {}; keyframe requests {}; decode {}/{} ms, present wait "
        "{}/{} ms, lag at arrival {}/{} ms, lag when shown {}/{} ms (avg/max); rtt {} ms",
        stats.period_ms,
        stats.packets_received,
        stats.packets_lost,
        stats.packets_ignored,
        stats.frames_received,
        stats.frames_lost,
        stats.frames_discarded,
        stats.frames_decoded,
        stats.frames_superseded,
        stats.frames_presented,
        stats.keyframe_requests,
        format_milliseconds(stats.decode_avg_us),
        format_milliseconds(stats.decode_max_us),
        format_milliseconds(stats.present_wait_avg_us),
        format_milliseconds(stats.present_wait_max_us),
        format_milliseconds(stats.arrival_lag_avg_us),
        format_milliseconds(stats.arrival_lag_max_us),
        format_milliseconds(stats.display_lag_avg_us),
        format_milliseconds(stats.display_lag_max_us),
        format_milliseconds(stats.round_trip_us)
    );
}

} // namespace viewport::protocol

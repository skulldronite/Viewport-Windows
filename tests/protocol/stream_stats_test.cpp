#include "protocol/stream_stats.hpp"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "common/byte_io.hpp"
#include "protocol/control_messages.hpp"

namespace viewport::protocol {
namespace {

/// Every field different, so a swapped or skipped field shows up.
[[nodiscard]] ClientStats sample_stats() {
    return ClientStats{
        .period_ms = 5000,
        .packets_received = 12'000,
        .packets_lost = 3,
        .packets_ignored = 4,
        .frames_received = 300,
        .frames_lost = 5,
        .frames_discarded = 6,
        .frames_decoded = 294,
        .frames_superseded = 7,
        .frames_presented = 287,
        .keyframe_requests = 8,
        .decode_avg_us = 2100,
        .decode_max_us = 4000,
        .present_wait_avg_us = 9000,
        .present_wait_max_us = 16'600,
        .arrival_lag_avg_us = 3250,
        .arrival_lag_max_us = 40'100,
        .display_lag_avg_us = 12'000,
        .display_lag_max_us = 55'000,
        .round_trip_us = 3456,
    };
}

TEST(StreamStatsTest, RoundTripsAsAControlMessage) {
    const ClientStats stats = sample_stats();
    const auto encoded = encode_control_message(stats);
    EXPECT_EQ(encoded.size(), 2 + k_client_stats_size);
    const auto decoded = decode_control_message(encoded);
    ASSERT_TRUE(decoded.has_value()) << decoded.error().describe();
    const ControlMessage expected{stats};
    EXPECT_EQ(*decoded, expected);
}

TEST(StreamStatsTest, WireLayoutIsFieldsInOrder) {
    ByteWriter writer;
    write_client_stats(writer, sample_stats());
    ByteReader reader{writer.view()};
    EXPECT_EQ(reader.read<std::uint32_t>(), 5000U);  // period
    EXPECT_EQ(reader.read<std::uint32_t>(), 12000U); // packets received
    EXPECT_EQ(reader.read<std::uint32_t>(), 3U);     // packets lost
    static_cast<void>(reader.read_bytes(k_client_stats_size - (4 * sizeof(std::uint32_t))));
    EXPECT_EQ(reader.read<std::uint32_t>(), 3456U); // round trip, last
    EXPECT_TRUE(reader.empty());
}

TEST(StreamStatsTest, TruncatedOrPaddedPayloadsAreRejected) {
    auto truncated = encode_control_message(sample_stats());
    truncated.pop_back();
    EXPECT_FALSE(decode_control_message(truncated).has_value());

    auto padded = encode_control_message(sample_stats());
    padded.push_back(std::byte{0});
    EXPECT_FALSE(decode_control_message(padded).has_value());
}

TEST(StreamStatsTest, DescriptionShowsMillisecondsWithOneDecimal) {
    EXPECT_EQ(format_milliseconds(0), "0.0");
    EXPECT_EQ(format_milliseconds(999), "0.9");
    EXPECT_EQ(format_milliseconds(16'667), "16.6");
    EXPECT_EQ(format_milliseconds(1'234'567), "1234.5");

    const std::string line = describe(sample_stats());
    EXPECT_NE(line.find("5000 ms"), std::string::npos);
    EXPECT_NE(line.find("lost 3"), std::string::npos);
    EXPECT_NE(line.find("shown 287"), std::string::npos);
    EXPECT_NE(line.find("lag at arrival 3.2/40.1 ms"), std::string::npos);
    EXPECT_NE(line.find("rtt 3.4 ms"), std::string::npos);
}

} // namespace
} // namespace viewport::protocol

#include "client/video/stream_statistics.hpp"

#include <gtest/gtest.h>

#include <cstdint>

#include "protocol/control_messages.hpp"
#include "protocol/video_framing.hpp"

namespace viewport::client {
namespace {

/// The host's clock is far ahead of the client's, as between two real PCs.
constexpr std::uint64_t k_host_epoch_us = 900'000'000'000;
constexpr std::uint64_t k_start_us = 1'000'000;

[[nodiscard]] protocol::AssembledFrame
frame_captured_at(std::uint64_t host_time_us, std::uint32_t skipped = 0) {
    return protocol::AssembledFrame{
        .info = protocol::FrameInfo{.capture_time_us = k_host_epoch_us + host_time_us},
        .data = {},
        .frames_skipped = skipped,
    };
}

TEST(StreamStatisticsTest, CountsEverythingInAPeriod) {
    StreamStatistics stats{k_start_us};
    stats.on_video_packet(0, 0);
    stats.on_video_packet(3, 1);
    stats.on_frame_complete(frame_captured_at(0, 2), k_start_us);
    stats.on_frames_discarded(4);
    stats.on_keyframe_request();
    stats.on_frame_decoded(2000);
    stats.on_frame_decoded(4000);
    stats.on_frame_superseded();
    stats.on_frame_presented(k_host_epoch_us, k_start_us, 9000);

    const auto report = stats.take(k_start_us + 5'000'000);
    EXPECT_EQ(report.period_ms, 5000U);
    EXPECT_EQ(report.packets_received, 2U);
    EXPECT_EQ(report.packets_lost, 3U);
    EXPECT_EQ(report.packets_ignored, 1U);
    EXPECT_EQ(report.frames_received, 1U);
    EXPECT_EQ(report.frames_lost, 2U);
    EXPECT_EQ(report.frames_discarded, 4U);
    EXPECT_EQ(report.frames_decoded, 2U);
    EXPECT_EQ(report.frames_superseded, 1U);
    EXPECT_EQ(report.frames_presented, 1U);
    EXPECT_EQ(report.keyframe_requests, 1U);
    EXPECT_EQ(report.decode_avg_us, 3000U);
    EXPECT_EQ(report.decode_max_us, 4000U);
    EXPECT_EQ(report.present_wait_avg_us, 9000U);
    EXPECT_EQ(report.round_trip_us, 0U);
}

TEST(StreamStatisticsTest, TakingAReportStartsANewPeriod) {
    StreamStatistics stats{k_start_us};
    stats.on_video_packet(1, 1);
    stats.on_frame_decoded(1000);
    static_cast<void>(stats.take(k_start_us + 5'000'000));

    const auto next = stats.take(k_start_us + 7'500'000);
    EXPECT_EQ(next.period_ms, 2500U);
    EXPECT_EQ(next.packets_received, 0U);
    EXPECT_EQ(next.packets_lost, 0U);
    EXPECT_EQ(next.frames_decoded, 0U);
    EXPECT_EQ(next.decode_max_us, 0U);
}

TEST(StreamStatisticsTest, LagIsMeasuredAgainstTheFastestFrame) {
    StreamStatistics stats{k_start_us};
    // Frames captured 16.7 ms apart; the second and third arrive 30 and 500 ms later than the
    // first did (relative to their capture), as when packets queue on a weak link.
    stats.on_frame_complete(frame_captured_at(0), k_start_us + 5000);
    stats.on_frame_complete(frame_captured_at(16'700), k_start_us + 16'700 + 5000 + 30'000);
    stats.on_frame_complete(frame_captured_at(33'400), k_start_us + 33'400 + 5000 + 500'000);
    // The third frame is shown 10 ms after it arrived.
    stats.on_frame_presented(k_host_epoch_us + 33'400, k_start_us + 33'400 + 5000 + 510'000, 1000);

    const auto report = stats.take(k_start_us + 5'000'000);
    EXPECT_EQ(report.arrival_lag_max_us, 500'000U);
    EXPECT_EQ(report.arrival_lag_avg_us, (0U + 30'000U + 500'000U) / 3U);
    EXPECT_EQ(report.display_lag_max_us, 510'000U);
}

TEST(StreamStatisticsTest, AFasterFrameLowersTheBaseline) {
    StreamStatistics stats{k_start_us};
    stats.on_frame_complete(frame_captured_at(0), k_start_us + 40'000);
    stats.on_frame_complete(frame_captured_at(10'000), k_start_us + 10'000 + 5000); // faster
    stats.on_frame_complete(frame_captured_at(20'000), k_start_us + 20'000 + 25'000);
    const auto report = stats.take(k_start_us + 5'000'000);
    EXPECT_EQ(report.arrival_lag_max_us, 20'000U); // the third, against the new baseline
}

TEST(StreamStatisticsTest, BaselineCarriesOverButExpiresAfterAMinute) {
    StreamStatistics stats{k_start_us};
    std::uint64_t now = k_start_us;
    stats.on_frame_complete(frame_captured_at(0), now + 5000);
    static_cast<void>(stats.take(now += 5'000'000));

    // A sustained 200 ms backlog in the next period still shows against the old baseline.
    stats.on_frame_complete(frame_captured_at(now - k_start_us), now + 205'000);
    EXPECT_EQ(stats.take(now += 5'000'000).arrival_lag_max_us, 200'000U);

    // Once the fast frame's period is more than k_baseline_periods reports old, it no longer
    // counts; the backlog frame's period (one report newer) is then the oldest still counted.
    for (std::size_t period = 0; period < StreamStatistics::k_baseline_periods - 1; ++period) {
        static_cast<void>(stats.take(now += 5'000'000));
    }
    stats.on_frame_complete(frame_captured_at(now - k_start_us), now + 205'000);
    EXPECT_EQ(stats.take(now += 5'000'000).arrival_lag_max_us, 0U);
}

TEST(StreamStatisticsTest, ClockOrderDoesNotMatter) {
    // The client's clock may be ahead of or behind the host's.
    StreamStatistics stats{k_host_epoch_us * 2};
    stats.on_frame_complete(frame_captured_at(0), k_host_epoch_us * 2);
    stats.on_frame_complete(frame_captured_at(1000), (k_host_epoch_us * 2) + 1000 + 7000);
    EXPECT_EQ(stats.take(k_host_epoch_us * 2).arrival_lag_max_us, 7000U);
}

} // namespace
} // namespace viewport::client

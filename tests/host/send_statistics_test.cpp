#include "host/video/send_statistics.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <string>

namespace viewport::host {
namespace {

constexpr std::uint64_t k_start_us = 10'000'000;

[[nodiscard]] bool contains(const std::string& text, const std::string& part) {
    return text.contains(part);
}

TEST(SendStatisticsTest, NothingIsReportedBeforeThePeriodEnds) {
    SendStatistics stats{k_start_us};
    EXPECT_FALSE(stats.report_if_due(k_start_us + 4'999'999).has_value());
    EXPECT_FALSE(stats.report_if_due(k_start_us - 1).has_value()); // clock went backwards
}

TEST(SendStatisticsTest, SummarisesFramesGapsEncodeTimeAndRate) {
    SendStatistics stats{k_start_us};
    // 300 frames 16.666 ms apart (60 fps), 10 KB each, one keyframe; encode 2 or 3 ms.
    for (std::uint64_t index = 0; index < 300; ++index) {
        const std::uint64_t sent = k_start_us + (index * 16'666);
        stats.on_frame_sent(sent, index % 2 == 0 ? 2000 : 3000, 10'000, index == 0);
    }
    const auto line = stats.report_if_due(k_start_us + 5'000'000);
    ASSERT_TRUE(line.has_value());
    EXPECT_TRUE(contains(*line, "5000 ms: 300 frames (60.0 fps, 1 keyframes)")) << *line;
    EXPECT_TRUE(contains(*line, "gap 16.6/16.6/16.6 ms")) << *line;
    EXPECT_TRUE(contains(*line, "encode 2.5/3.0 ms")) << *line;
    EXPECT_TRUE(contains(*line, "4.8 Mbps")) << *line; // 3 MB in 5 s
    EXPECT_TRUE(contains(*line, "largest frame 10 KB")) << *line;
}

TEST(SendStatisticsTest, IdlePausesAreNotGaps) {
    SendStatistics stats{k_start_us};
    stats.on_frame_sent(k_start_us, 1000, 100, false);
    stats.on_frame_sent(k_start_us + 14'000, 1000, 100, false);
    stats.on_frame_sent(k_start_us + 2'000'000, 1000, 100, false); // desktop was static
    stats.on_frame_sent(k_start_us + 2'021'000, 1000, 100, false);
    const auto line = stats.report_if_due(k_start_us + 5'000'000);
    ASSERT_TRUE(line.has_value());
    EXPECT_TRUE(contains(*line, "gap 14.0/17.5/21.0 ms")) << *line;
}

TEST(SendStatisticsTest, CountsDrawnCapturedAndReplacedImages) {
    SendStatistics stats{k_start_us};
    stats.on_image_captured(1, false);
    stats.on_image_captured(3, true); // two draws missed, and the earlier image never encoded
    const auto line = stats.report_if_due(k_start_us + 5'000'000);
    ASSERT_TRUE(line.has_value());
    EXPECT_TRUE(contains(*line, "desktop drawn 4, captured 2, replaced 1")) << *line;
    const auto next = stats.report_if_due(k_start_us + 10'000'000);
    ASSERT_TRUE(next.has_value());
    EXPECT_TRUE(contains(*next, "desktop drawn 0, captured 0, replaced 0")) << *next;
}

TEST(SendStatisticsTest, EachReportStartsANewPeriod) {
    SendStatistics stats{k_start_us};
    stats.on_frame_sent(k_start_us, 1000, 100, true);
    ASSERT_TRUE(stats.report_if_due(k_start_us + 5'000'000).has_value());
    EXPECT_FALSE(stats.report_if_due(k_start_us + 9'000'000).has_value());

    const auto quiet = stats.report_if_due(k_start_us + 10'000'000);
    ASSERT_TRUE(quiet.has_value());
    EXPECT_TRUE(contains(*quiet, "5000 ms: 0 frames (0.0 fps, 0 keyframes)")) << *quiet;
    EXPECT_TRUE(contains(*quiet, "gap 0.0/0.0/0.0 ms")) << *quiet;
}

} // namespace
} // namespace viewport::host

#include "common/sample_summary.hpp"

#include <gtest/gtest.h>

namespace viewport {
namespace {

TEST(SampleSummaryTest, EmptySummaryReportsZeros) {
    const SampleSummary summary;
    EXPECT_TRUE(summary.empty());
    EXPECT_EQ(summary.count(), 0U);
    EXPECT_EQ(summary.min(), 0U);
    EXPECT_EQ(summary.average(), 0U);
    EXPECT_EQ(summary.max(), 0U);
}

TEST(SampleSummaryTest, TracksMinimumAverageAndMaximum) {
    SampleSummary summary;
    for (const unsigned value : {14U, 21U, 14U, 18U}) {
        summary.add(value);
    }
    EXPECT_FALSE(summary.empty());
    EXPECT_EQ(summary.count(), 4U);
    EXPECT_EQ(summary.min(), 14U);
    EXPECT_EQ(summary.average(), 16U); // 67 / 4, rounded down
    EXPECT_EQ(summary.max(), 21U);
}

} // namespace
} // namespace viewport

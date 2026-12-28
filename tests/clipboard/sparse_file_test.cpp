#include "clipboard/sparse_file.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <limits>

namespace viewport::clipboard {
namespace {

TEST(RangeSetTest, RangesThatTouchOrOverlapAreOne) {
    RangeSet ranges;
    EXPECT_FALSE(ranges.contains(0));
    EXPECT_EQ(ranges.next_after(0), std::numeric_limits<std::uint64_t>::max());

    ranges.add(10, 20);
    ranges.add(30, 40);
    EXPECT_TRUE(ranges.contains(10));
    EXPECT_FALSE(ranges.contains(20));
    EXPECT_EQ(ranges.next_after(20), 30U);
    EXPECT_EQ(ranges.start_with(20), 10U);
    EXPECT_EQ(ranges.start_with(25), 25U);

    ranges.add(20, 30);
    EXPECT_TRUE(ranges.contains(25));
    EXPECT_EQ(ranges.start_with(40), 10U);
    EXPECT_EQ(ranges.next_after(10), std::numeric_limits<std::uint64_t>::max());

    ranges.add(0, 100);
    ranges.add(5, 5); // nothing
    EXPECT_EQ(ranges.start_with(100), 0U);
    EXPECT_FALSE(ranges.contains(100));
}

} // namespace
} // namespace viewport::clipboard

// The About window's text helpers.

#include <gtest/gtest.h>

#include "about/capabilities.hpp"

namespace viewport::about {
namespace {

TEST(AboutTest, NamesTheCodecsThisPcHandles) {
    EXPECT_EQ(describe({.h264 = true, .h265 = true}), "H.264 and H.265");
    EXPECT_EQ(describe({.h264 = true, .h265 = false}), "H.264");
    EXPECT_EQ(describe({.h264 = false, .h265 = true}), "H.265");
    EXPECT_EQ(describe({}), "none");
}

} // namespace
} // namespace viewport::about

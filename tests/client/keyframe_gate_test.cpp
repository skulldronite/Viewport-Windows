#include "client/video/keyframe_gate.hpp"

#include <gtest/gtest.h>

#include <chrono>

namespace viewport::client {
namespace {

using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

TEST(KeyframeGateTest, DropsEverythingUntilTheFirstKeyframe) {
    KeyframeGate gate;
    const auto start = Clock::now();
    const auto first = gate.on_frame(false, 0, start);
    EXPECT_FALSE(first.decode);
    EXPECT_TRUE(first.request_keyframe);

    const auto key = gate.on_frame(true, 0, start + 10ms);
    EXPECT_TRUE(key.decode);
    EXPECT_FALSE(key.request_keyframe);
    EXPECT_TRUE(gate.on_frame(false, 0, start + 20ms).decode);
}

TEST(KeyframeGateTest, RequestsAreRateLimited) {
    KeyframeGate gate;
    const auto start = Clock::now();
    EXPECT_TRUE(gate.on_frame(false, 0, start).request_keyframe);
    EXPECT_FALSE(gate.on_frame(false, 0, start + 100ms).request_keyframe);
    EXPECT_TRUE(gate.on_frame(false, 0, start + KeyframeGate::k_request_interval).request_keyframe);
}

TEST(KeyframeGateTest, LostFramesStopDecodingUntilTheNextKeyframe) {
    KeyframeGate gate;
    const auto start = Clock::now();
    ASSERT_TRUE(gate.on_frame(true, 0, start).decode);
    const auto gap = gate.on_frame(false, 2, start + 16ms);
    EXPECT_FALSE(gap.decode);
    EXPECT_TRUE(gap.request_keyframe);
    EXPECT_TRUE(gate.waiting_for_keyframe());
    EXPECT_FALSE(gate.on_frame(false, 0, start + 33ms).decode);
    EXPECT_TRUE(gate.on_frame(true, 0, start + 50ms).decode);
}

TEST(KeyframeGateTest, DecoderErrorsWaitForAKeyframe) {
    KeyframeGate gate;
    const auto start = Clock::now();
    ASSERT_TRUE(gate.on_frame(true, 0, start).decode);
    gate.on_decode_error();
    EXPECT_FALSE(gate.on_frame(false, 0, start + 16ms).decode);
}

TEST(KeyframeGateTest, AKeyframeAfterAGapIsDecoded) {
    KeyframeGate gate;
    const auto start = Clock::now();
    ASSERT_TRUE(gate.on_frame(true, 0, start).decode);
    EXPECT_TRUE(gate.on_frame(true, 5, start + 16ms).decode);
}

} // namespace
} // namespace viewport::client

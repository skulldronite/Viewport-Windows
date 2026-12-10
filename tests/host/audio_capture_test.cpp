// Needs this PC's default output device; skipped where there is none. Records for a moment and
// plays nothing, so it is silent.

#include <combaseapi.h>

#include <wil/resource.h>

#include <gtest/gtest.h>

#include <chrono>
#include <cstddef>
#include <span>
#include <thread>
#include <vector>

#include "host/audio/audio_streamer.hpp"
#include "host/audio/loopback_capture.hpp"

namespace viewport::host {
namespace {

using namespace std::chrono_literals;

TEST(AudioCaptureTest, LoopbackOpensAndReadsWithoutError) {
    const auto com = wil::CoInitializeEx_failfast(COINIT_MULTITHREADED);
    auto capture = LoopbackCapture::open();
    if (!capture) {
        GTEST_SKIP() << "no audio output to capture: " << capture.error().describe();
    }
    std::vector<float> samples;
    for (int round = 0; round < 10; ++round) {
        ASSERT_TRUE(capture->read(samples).has_value());
        std::this_thread::sleep_for(10ms);
    }
    EXPECT_EQ(samples.size() % 2, 0U); // whole stereo pairs only
}

TEST(AudioCaptureTest, StreamerStartsAndStopsCleanly) {
    auto streamer = AudioStreamer::start([](std::span<const std::byte>) {});
    ASSERT_TRUE(streamer.has_value()) << streamer.error().describe();
    std::this_thread::sleep_for(100ms);
    streamer->reset(); // joins its thread
}

} // namespace
} // namespace viewport::host

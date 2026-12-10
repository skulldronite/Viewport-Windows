// Needs this PC's default output device; skipped where there is none. Plays only silence.

#include "client/audio/audio_output.hpp"

#include <windows.h>

#include <combaseapi.h>

#include <wil/resource.h>

#include <gtest/gtest.h>

#include <cstddef>
#include <vector>

#include "client/audio/audio_player.hpp"

namespace viewport::client {
namespace {

TEST(AudioOutputTest, OpensAndTakesSilence) {
    const auto com = wil::CoInitializeEx_failfast(COINIT_MULTITHREADED);
    auto output = AudioOutput::open();
    if (!output) {
        GTEST_SKIP() << "no audio output: " << output.error().describe();
    }
    EXPECT_GT(output->period(), 0U);
    for (int round = 0; round < 5; ++round) {
        WaitForSingleObject(output->event(), 100);
        const auto room = output->writable();
        ASSERT_TRUE(room.has_value()) << room.error().describe();
        const std::vector<float> silence(std::size_t{*room} * 2, 0.0F);
        ASSERT_TRUE(output->write(silence).has_value());
    }
}

TEST(AudioOutputTest, PlayerStartsAndStopsCleanly) {
    auto player = AudioPlayer::start();
    ASSERT_TRUE(player.has_value()) << player.error().describe();
    Sleep(100);
    player->reset(); // joins its thread
}

} // namespace
} // namespace viewport::client

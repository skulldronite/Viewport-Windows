#include "client/input/local_keys.hpp"

#include <windows.h>

#include <gtest/gtest.h>

namespace viewport::client {
namespace {

TEST(LocalKeysTest, VolumeAndMuteAreVolumeKeys) {
    EXPECT_TRUE(is_volume_key(VK_VOLUME_UP));
    EXPECT_TRUE(is_volume_key(VK_VOLUME_DOWN));
    EXPECT_TRUE(is_volume_key(VK_VOLUME_MUTE));
}

TEST(LocalKeysTest, OtherKeysAreNot) {
    for (const WPARAM key :
         {WPARAM{'A'}, WPARAM{VK_MEDIA_PLAY_PAUSE}, WPARAM{VK_F1}, WPARAM{VK_LWIN}}) {
        EXPECT_FALSE(is_volume_key(key)) << key;
    }
}

} // namespace
} // namespace viewport::client

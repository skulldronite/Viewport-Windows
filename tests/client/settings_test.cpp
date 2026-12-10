#include "client/settings.hpp"

#include <gtest/gtest.h>

namespace viewport::client {
namespace {

TEST(SettingsTest, DefaultsKeepTheLaptopAwakeAndPlaySound) {
    EXPECT_TRUE(ClientSettings{}.keep_awake);
    EXPECT_TRUE(ClientSettings{}.audio);
    EXPECT_EQ(parse_settings(""), ClientSettings{});
}

TEST(SettingsTest, RoundTrips) {
    for (const bool keep_awake : {true, false}) {
        for (const bool audio : {true, false}) {
            const ClientSettings settings{.keep_awake = keep_awake, .audio = audio};
            EXPECT_EQ(parse_settings(format_settings(settings)), settings);
        }
    }
}

TEST(SettingsTest, ToleratesSpacesWindowsLineEndingsAndUnknownLines) {
    const auto settings =
        parse_settings("# notes\r\nvolume = 7\r\n  keep_awake = 0 \r\nnonsense\r\n");
    EXPECT_FALSE(settings.keep_awake);
}

TEST(SettingsTest, OlderFilesWithoutTheAudioLineKeepSoundOn) {
    const auto settings = parse_settings("keep_awake=0\n");
    EXPECT_FALSE(settings.keep_awake);
    EXPECT_TRUE(settings.audio);
    EXPECT_FALSE(parse_settings("audio=0\n").audio);
}

TEST(SettingsTest, InvalidValuesKeepTheDefault) {
    EXPECT_TRUE(parse_settings("keep_awake=maybe\n").keep_awake);
    EXPECT_TRUE(parse_settings("keep_awake=\n").keep_awake);
}

} // namespace
} // namespace viewport::client

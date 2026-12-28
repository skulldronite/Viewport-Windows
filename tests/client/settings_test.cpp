#include "client/settings.hpp"

#include <gtest/gtest.h>

namespace viewport::client {
namespace {

TEST(SettingsTest, DefaultsKeepTheLaptopAwakeAndPlaySound) {
    EXPECT_TRUE(ClientSettings{}.keep_awake);
    EXPECT_TRUE(ClientSettings{}.audio);
    EXPECT_EQ(ClientSettings{}.clipboard, protocol::ClipboardMode::TextAndImages);
    EXPECT_EQ(parse_settings(""), ClientSettings{});
}

TEST(SettingsTest, RoundTrips) {
    for (const bool keep_awake : {true, false}) {
        for (const bool audio : {true, false}) {
            for (const bool never_enlarge : {true, false}) {
                const ClientSettings settings{
                    .keep_awake = keep_awake,
                    .audio = audio,
                    .never_enlarge = never_enlarge,
                };
                EXPECT_EQ(parse_settings(format_settings(settings)), settings);
            }
        }
    }
}

TEST(SettingsTest, PictureSizeAndBitrateAreRemembered) {
    const ClientSettings settings{
        .quality = {
            .picture_size = PictureSize::Full,
            .bitrate_mbps = 50,
            .match_display = true,
            .full_colour = true,
            .encoder_effort = 6,
        },
    };
    EXPECT_EQ(parse_settings(format_settings(settings)), settings);
    EXPECT_EQ(parse_settings("picture_size=?\nbitrate_mbps=7\n"), ClientSettings{});
}

TEST(SettingsTest, TheVideoFormatIsAutomaticUnlessH264IsChosen) {
    EXPECT_FALSE(ClientSettings{}.quality.h264_only);
    const ClientSettings chosen{.quality = {.h264_only = true}};
    EXPECT_EQ(parse_settings(format_settings(chosen)), chosen);
    EXPECT_FALSE(parse_settings("video_format=auto\n").quality.h264_only);
    EXPECT_FALSE(parse_settings("video_format=vp9\n").quality.h264_only);
}

TEST(SettingsTest, TheTileSharesTheTaskbarIconUnlessAskedNotTo) {
    EXPECT_FALSE(ClientSettings{}.separate_tile_icon);
    const ClientSettings chosen{.separate_tile_icon = true};
    EXPECT_EQ(parse_settings(format_settings(chosen)), chosen);
}

TEST(SettingsTest, CopiedFilesWaitForThePasteUnlessAskedNotTo) {
    EXPECT_FALSE(ClientSettings{}.send_copies_at_once);
    const ClientSettings chosen{.send_copies_at_once = true};
    EXPECT_EQ(parse_settings(format_settings(chosen)), chosen);
}

TEST(SettingsTest, PicturesStretchUnlessAskedNotTo) {
    EXPECT_FALSE(ClientSettings{}.never_enlarge);
    EXPECT_FALSE(parse_settings("keep_awake=1\naudio=1\n").never_enlarge);
    EXPECT_TRUE(parse_settings("never_enlarge=1\n").never_enlarge);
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

TEST(SettingsTest, TheSharedClipboardChoiceIsRemembered) {
    using protocol::ClipboardMode;
    for (const auto mode :
         {ClipboardMode::Off, ClipboardMode::TextAndImages, ClipboardMode::Everything}) {
        const ClientSettings chosen{.clipboard = mode};
        EXPECT_EQ(parse_settings(format_settings(chosen)), chosen);
    }
    EXPECT_EQ(parse_settings("audio=0\n").clipboard, ClipboardMode::TextAndImages);
    EXPECT_EQ(parse_settings("clipboard=7\n").clipboard, ClipboardMode::TextAndImages);
}

TEST(SettingsTest, TheEarlierClipboardSwitchKeepsItsMeaning) {
    using protocol::ClipboardMode;
    EXPECT_EQ(parse_settings("clipboard=0\n").clipboard, ClipboardMode::Off);
    EXPECT_EQ(parse_settings("clipboard=1\n").clipboard, ClipboardMode::TextAndImages);
}
TEST(SettingsTest, InvalidValuesKeepTheDefault) {
    EXPECT_TRUE(parse_settings("keep_awake=maybe\n").keep_awake);
    EXPECT_TRUE(parse_settings("keep_awake=\n").keep_awake);
}

} // namespace
} // namespace viewport::client

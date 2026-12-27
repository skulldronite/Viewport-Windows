#include "client/stream_quality.hpp"

#include <gtest/gtest.h>

#include <cstdint>

#include "protocol/constants.hpp"
#include "protocol/control_messages.hpp"

namespace viewport::client {
namespace {

constexpr PixelSize k_screen{.width = 1600, .height = 900};

[[nodiscard]] protocol::StreamRequest requested(const StreamQuality& quality) {
    protocol::StreamRequest request;
    apply_quality(request, quality, k_screen);
    return request;
}

TEST(StreamQualityTest, TheDefaultMatchesThisScreenAtAnAutomaticBitrate) {
    const auto request = requested({});
    EXPECT_EQ(request.width, 1600);
    EXPECT_EQ(request.height, 900);
    EXPECT_EQ(request.bitrate_kbps, protocol::k_automatic_bitrate);
}

TEST(StreamQualityTest, FullAsksForMoreThanAnyScreen) {
    const auto request = requested({.picture_size = PictureSize::Full});
    EXPECT_EQ(request.width, protocol::k_max_stream_dimension);
    EXPECT_EQ(request.height, protocol::k_max_stream_dimension);
}

TEST(StreamQualityTest, FixedSizesAndBitratesAreAskedFor) {
    const auto request = requested({.picture_size = PictureSize::Up720p, .bitrate_mbps = 35});
    EXPECT_EQ(request.width, 1280);
    EXPECT_EQ(request.height, 720);
    EXPECT_EQ(request.bitrate_kbps, 35'000U);
    EXPECT_EQ(requested({.picture_size = PictureSize::Up1080p}).height, 1080);
}

TEST(StreamQualityTest, MatchingTheScreenSendsItsSizeAndZoom) {
    protocol::StreamRequest request;
    apply_quality(
        request, {.picture_size = PictureSize::Up720p, .match_display = true}, k_screen, 125
    );
    EXPECT_EQ(request.width, 1600);
    EXPECT_EQ(request.height, 900);
    EXPECT_EQ(request.display_scale_percent, 125);
    EXPECT_EQ(requested({}).display_scale_percent, 0); // not asked: the PC's screen stays
}

TEST(StreamQualityTest, FullColourIsAskedForOnlyWhenChosen) {
    EXPECT_TRUE(requested({.full_colour = true}).full_colour);
    EXPECT_FALSE(requested({}).full_colour);
}

TEST(StreamQualityTest, TheEncoderEffortIsPassedOnAndParsedInRange) {
    EXPECT_EQ(requested({.encoder_effort = 7}).encoder_effort, 7);
    EXPECT_EQ(parse_encoder_effort("1"), 1);
    EXPECT_FALSE(parse_encoder_effort("0").has_value());
    EXPECT_FALSE(parse_encoder_effort("8").has_value());
    EXPECT_FALSE(parse_encoder_effort("4x").has_value());
}

TEST(StreamQualityTest, SizeNamesRoundTrip) {
    for (const auto size :
         {PictureSize::MatchScreen, PictureSize::Full, PictureSize::Up1080p, PictureSize::Up720p}) {
        EXPECT_EQ(parse_picture_size(picture_size_name(size)), size);
    }
    EXPECT_FALSE(parse_picture_size("huge").has_value());
}

TEST(StreamQualityTest, OnlyOfferedBitratesAreAccepted) {
    EXPECT_EQ(parse_bitrate_mbps("0"), 0U);
    EXPECT_EQ(parse_bitrate_mbps("50"), 50U);
    EXPECT_FALSE(parse_bitrate_mbps("51").has_value());
    EXPECT_FALSE(parse_bitrate_mbps("20x").has_value());
    EXPECT_FALSE(parse_bitrate_mbps("").has_value());
}

} // namespace
} // namespace viewport::client

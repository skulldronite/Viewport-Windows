#include "host/broker/stream_config.hpp"

#include <gtest/gtest.h>

#include <cstdint>

#include "protocol/control_messages.hpp"

namespace viewport::host {
namespace {

[[nodiscard]] protocol::StreamRequest request_for(std::uint16_t width, std::uint16_t height) {
    return protocol::StreamRequest{
        .preference = protocol::CodecPreference::Automatic,
        .decodes_h264 = true,
        .decodes_hevc = true,
        .width = width,
        .height = height,
        .frame_rate = 60,
        .bitrate_kbps = 30'000,
    };
}

TEST(StreamConfigTest, QhdDesktopFitsAFullHdLaptopExactly) {
    const auto stream =
        choose_stream(request_for(1920, 1080), SourceSize{.width = 2560, .height = 1440});
    EXPECT_EQ(stream.width, 1920);
    EXPECT_EQ(stream.height, 1080);
}

TEST(StreamConfigTest, NeverUpscalesASmallerSource) {
    const auto stream =
        choose_stream(request_for(2560, 1440), SourceSize{.width = 1366, .height = 768});
    EXPECT_EQ(stream.width, 1366);
    EXPECT_EQ(stream.height, 768);
}

TEST(StreamConfigTest, KeepsTheAspectRatioOfAWiderSource) {
    // 3440x1440 ultrawide into 1920x1080: width-limited, 1920 x 803.7 -> even 802.
    const auto stream =
        choose_stream(request_for(1920, 1080), SourceSize{.width = 3440, .height = 1440});
    EXPECT_EQ(stream.width, 1920);
    EXPECT_EQ(stream.height, 802);
}

TEST(StreamConfigTest, KeepsTheAspectRatioOfATallerSource) {
    // 1920x1200 (16:10) into 1920x1080: height-limited, 1728 x 1080.
    const auto stream =
        choose_stream(request_for(1920, 1080), SourceSize{.width = 1920, .height = 1200});
    EXPECT_EQ(stream.width, 1728);
    EXPECT_EQ(stream.height, 1080);
}

TEST(StreamConfigTest, DimensionsAreAlwaysEven) {
    const auto stream =
        choose_stream(request_for(1001, 1001), SourceSize{.width = 1001, .height = 999});
    EXPECT_EQ(stream.width % 2, 0);
    EXPECT_EQ(stream.height % 2, 0);
}

TEST(StreamConfigTest, FrameRateIsCappedAtSixty) {
    auto request = request_for(1920, 1080);
    request.frame_rate = 144;
    EXPECT_EQ(choose_stream(request, SourceSize{.width = 2560, .height = 1440}).frame_rate, 60);
    request.frame_rate = 30;
    EXPECT_EQ(choose_stream(request, SourceSize{.width = 2560, .height = 1440}).frame_rate, 30);
}

TEST(StreamConfigTest, CodecFollowsPreferenceAndCapability) {
    auto request = request_for(1920, 1080);
    EXPECT_EQ(
        choose_stream(request, SourceSize{.width = 2560, .height = 1440}).codec,
        protocol::Codec::Hevc
    );

    request.decodes_hevc = false;
    EXPECT_EQ(
        choose_stream(request, SourceSize{.width = 2560, .height = 1440}).codec,
        protocol::Codec::H264
    );

    request.decodes_hevc = true;
    request.preference = protocol::CodecPreference::H264;
    EXPECT_EQ(
        choose_stream(request, SourceSize{.width = 2560, .height = 1440}).codec,
        protocol::Codec::H264
    );
}

TEST(StreamConfigTest, BitrateIsPassedThrough) {
    auto request = request_for(1920, 1080);
    request.bitrate_kbps = 45'000;
    EXPECT_EQ(
        choose_stream(request, SourceSize{.width = 2560, .height = 1440}).bitrate_kbps, 45'000U
    );
}

} // namespace
} // namespace viewport::host

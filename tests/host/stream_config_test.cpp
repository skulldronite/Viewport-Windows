#include "host/broker/stream_config.hpp"

#include <gtest/gtest.h>

#include <cstdint>

#include "protocol/constants.hpp"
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
    const auto stream = choose_stream(
        request_for(1920, 1080), SourceSize{.width = 2560, .height = 1440}, protocol::Codec::Hevc
    );
    EXPECT_EQ(stream.width, 1920);
    EXPECT_EQ(stream.height, 1080);
}

TEST(StreamConfigTest, NeverUpscalesASmallerSource) {
    const auto stream = choose_stream(
        request_for(2560, 1440), SourceSize{.width = 1366, .height = 768}, protocol::Codec::Hevc
    );
    EXPECT_EQ(stream.width, 1366);
    EXPECT_EQ(stream.height, 768);
}

TEST(StreamConfigTest, KeepsTheAspectRatioOfAWiderSource) {
    // 3440x1440 ultrawide into 1920x1080: width-limited, 1920 x 803.7 -> even 802.
    const auto stream = choose_stream(
        request_for(1920, 1080), SourceSize{.width = 3440, .height = 1440}, protocol::Codec::Hevc
    );
    EXPECT_EQ(stream.width, 1920);
    EXPECT_EQ(stream.height, 802);
}

TEST(StreamConfigTest, KeepsTheAspectRatioOfATallerSource) {
    // 1920x1200 (16:10) into 1920x1080: height-limited, 1728 x 1080.
    const auto stream = choose_stream(
        request_for(1920, 1080), SourceSize{.width = 1920, .height = 1200}, protocol::Codec::Hevc
    );
    EXPECT_EQ(stream.width, 1728);
    EXPECT_EQ(stream.height, 1080);
}

TEST(StreamConfigTest, DimensionsAreAlwaysEven) {
    const auto stream = choose_stream(
        request_for(1001, 1001), SourceSize{.width = 1001, .height = 999}, protocol::Codec::Hevc
    );
    EXPECT_EQ(stream.width % 2, 0);
    EXPECT_EQ(stream.height % 2, 0);
}

TEST(StreamConfigTest, FrameRateIsCappedAtSixty) {
    auto request = request_for(1920, 1080);
    request.frame_rate = 144;
    EXPECT_EQ(
        choose_stream(request, SourceSize{.width = 2560, .height = 1440}, protocol::Codec::Hevc)
            .frame_rate,
        60
    );
    request.frame_rate = 30;
    EXPECT_EQ(
        choose_stream(request, SourceSize{.width = 2560, .height = 1440}, protocol::Codec::Hevc)
            .frame_rate,
        30
    );
}

TEST(StreamConfigTest, CodecFollowsPreferenceAndCapability) {
    constexpr EncoderSupport k_both{.h264 = true, .hevc = true};
    auto request = request_for(1920, 1080);
    EXPECT_EQ(choose_codec(request, k_both), protocol::Codec::Hevc);

    request.decodes_hevc = false;
    EXPECT_EQ(choose_codec(request, k_both), protocol::Codec::H264);

    request.decodes_hevc = true;
    request.preference = protocol::CodecPreference::H264;
    EXPECT_EQ(choose_codec(request, k_both), protocol::Codec::H264);
}

TEST(StreamConfigTest, CodecIsOneBothSidesSupport) {
    auto request = request_for(1920, 1080);
    // An encoder without HEVC (Intel HD 4000/4400): H.264 even though the laptop prefers HEVC.
    EXPECT_EQ(choose_codec(request, EncoderSupport{.h264 = true}), protocol::Codec::H264);
    request.preference = protocol::CodecPreference::Hevc;
    EXPECT_EQ(choose_codec(request, EncoderSupport{.h264 = true}), protocol::Codec::H264);
    // Nothing in common.
    request.decodes_h264 = false;
    EXPECT_FALSE(choose_codec(request, EncoderSupport{.h264 = true}).has_value());
    EXPECT_FALSE(choose_codec(request_for(1920, 1080), EncoderSupport{}).has_value());
}

TEST(StreamConfigTest, AFixedBitrateIsPassedThrough) {
    auto request = request_for(1920, 1080);
    request.bitrate_kbps = 45'000;
    EXPECT_EQ(
        choose_stream(request, SourceSize{.width = 2560, .height = 1440}, protocol::Codec::Hevc)
            .bitrate_kbps,
        45'000U
    );
}

TEST(StreamConfigTest, AutomaticBitrateFollowsTheChosenStream) {
    auto thinkpad = request_for(1920, 1080);
    thinkpad.bitrate_kbps = protocol::k_automatic_bitrate;
    const auto hevc =
        choose_stream(thinkpad, SourceSize{.width = 2560, .height = 1440}, protocol::Codec::Hevc);
    EXPECT_EQ(hevc.bitrate_kbps, 29'800U); // HEVC 1920 x 1080 at 60 fps

    auto dell = request_for(1366, 768);
    dell.decodes_hevc = false;
    dell.bitrate_kbps = protocol::k_automatic_bitrate;
    const auto h264 =
        choose_stream(dell, SourceSize{.width = 2560, .height = 1440}, protocol::Codec::H264);
    EXPECT_EQ(h264.width, 1364); // 16:9 of a 1366 x 768 screen, even
    EXPECT_EQ(h264.bitrate_kbps, 21'300U);

    // An Intel host without HEVC: H.264 gets more bits than HEVC would for the same picture.
    const auto intel =
        choose_stream(thinkpad, SourceSize{.width = 1600, .height = 900}, protocol::Codec::H264);
    EXPECT_EQ(intel.bitrate_kbps, 29'300U);
    EXPECT_GT(
        automatic_bitrate_kbps(protocol::Codec::H264, 1600, 900, 60),
        automatic_bitrate_kbps(protocol::Codec::Hevc, 1600, 900, 60)
    );
}

TEST(StreamConfigTest, AutomaticBitrateIsClamped) {
    EXPECT_EQ(
        automatic_bitrate_kbps(protocol::Codec::H264, 640, 360, 30), k_min_automatic_bitrate_kbps
    );
    EXPECT_EQ(
        automatic_bitrate_kbps(protocol::Codec::Hevc, 3840, 2160, 60), k_max_automatic_bitrate_kbps
    );
    // 2560 x 1440 at 60 fps: 53 Mbps by the formula, capped.
    EXPECT_EQ(
        automatic_bitrate_kbps(protocol::Codec::Hevc, 2560, 1440, 60), k_max_automatic_bitrate_kbps
    );
    EXPECT_EQ(automatic_bitrate_kbps(protocol::Codec::Hevc, 1920, 1080, 30), 14'900U);
}

TEST(StreamConfigTest, FullColourGetsHalfAsManyBitsAgain) {
    auto request = request_for(1600, 900);
    request.full_colour = true;
    request.bitrate_kbps = protocol::k_automatic_bitrate;
    const auto stream =
        choose_stream(request, SourceSize{.width = 1600, .height = 900}, protocol::Codec::H264);
    EXPECT_TRUE(stream.full_colour);
    EXPECT_EQ(stream.height, 900); // the picture's height; the coded frame is taller
    EXPECT_EQ(stream.bitrate_kbps, 44'000U);
}

TEST(StreamConfigTest, FullColourIsRefusedWhenTheFrameWouldBeTooTall) {
    auto request = request_for(2560, 1600);
    request.full_colour = true;
    const auto stream =
        choose_stream(request, SourceSize{.width = 2560, .height = 1600}, protocol::Codec::H264);
    EXPECT_FALSE(stream.full_colour);
}

} // namespace
} // namespace viewport::host

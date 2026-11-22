#include "protocol/control_messages.hpp"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <span>
#include <vector>

#include "protocol/constants.hpp"

namespace viewport::protocol {
namespace {

[[nodiscard]] std::vector<std::byte> bytes_of(std::initializer_list<unsigned> values) {
    std::vector<std::byte> result;
    for (const unsigned value : values) {
        result.push_back(static_cast<std::byte>(value));
    }
    return result;
}

[[nodiscard]] StreamRequest valid_request() {
    return StreamRequest{
        .preference = CodecPreference::Hevc,
        .decodes_h264 = true,
        .decodes_hevc = true,
        .width = 1920,
        .height = 1080,
        .frame_rate = 60,
        .bitrate_kbps = 30'000,
    };
}

[[nodiscard]] StreamStarted valid_started() {
    return StreamStarted{
        .codec = Codec::Hevc,
        .width = 1920,
        .height = 1080,
        .frame_rate = 60,
        .bitrate_kbps = 30'000,
    };
}

void expect_rejected(std::span<const std::byte> bytes) {
    const auto decoded = decode_control_message(bytes);
    ASSERT_FALSE(decoded.has_value());
    EXPECT_EQ(decoded.error().kind(), ErrorKind::Protocol);
}

void expect_rejected(const ControlMessage& message) {
    expect_rejected(encode_control_message(message));
}

TEST(ControlMessagesTest, EveryMessageRoundTrips) {
    const std::vector<ControlMessage> messages{
        valid_request(),
        valid_started(),
        KeyframeRequest{},
        Ping{.sequence = 7, .sent_at_us = 123'456'789},
        Pong{.sequence = 7, .ping_sent_at_us = 123'456'789, .replied_at_us = 987'654'321},
        Disconnect{.reason = DisconnectReason::HostShuttingDown},
        SecureAttention{},
    };
    for (const auto& message : messages) {
        const auto decoded = decode_control_message(encode_control_message(message));
        ASSERT_TRUE(decoded.has_value()) << decoded.error().describe();
        EXPECT_EQ(*decoded, message);
    }
}

TEST(ControlMessagesTest, StreamRequestWireLayoutIsStable) {
    const auto encoded = encode_control_message(valid_request());
    const auto expected = bytes_of({
        0x01,
        0x00, // type: StreamRequest
        0x02, // preference: HEVC
        0x03, // decoders: H.264 | HEVC
        0x80,
        0x07, // width 1920
        0x38,
        0x04, // height 1080
        0x3C, // 60 fps
        0x30,
        0x75,
        0x00,
        0x00, // 30000 kbps
    });
    EXPECT_EQ(encoded, expected);
}

TEST(ControlMessagesTest, RejectsEmptyAndTruncatedInput) {
    expect_rejected(std::span<const std::byte>{});
    expect_rejected(bytes_of({0x01}));

    auto truncated = encode_control_message(valid_request());
    truncated.pop_back();
    expect_rejected(truncated);
}

TEST(ControlMessagesTest, RejectsUnknownTypeAndTrailingBytes) {
    expect_rejected(bytes_of({0xFF, 0x7F}));

    auto padded = encode_control_message(KeyframeRequest{});
    padded.push_back(std::byte{0});
    expect_rejected(padded);
}

TEST(ControlMessagesTest, RejectsOversizedInput) {
    auto oversized = encode_control_message(KeyframeRequest{});
    oversized.resize(k_max_control_message_size + 1);
    expect_rejected(oversized);
}

TEST(ControlMessagesTest, RejectsStreamRequestWithoutDecoders) {
    auto request = valid_request();
    request.preference = CodecPreference::Automatic;
    request.decodes_h264 = false;
    request.decodes_hevc = false;
    expect_rejected(request);
}

TEST(ControlMessagesTest, RejectsPreferenceTheClientCannotDecode) {
    auto request = valid_request();
    request.decodes_hevc = false;
    expect_rejected(request);
}

TEST(ControlMessagesTest, RejectsUnknownDecoderBitsAndEnumValues) {
    auto unknown_bit = encode_control_message(valid_request());
    unknown_bit.at(3) = std::byte{0x07};
    expect_rejected(unknown_bit);

    auto bad_preference = encode_control_message(valid_request());
    bad_preference.at(2) = std::byte{0x09};
    expect_rejected(bad_preference);

    expect_rejected(bytes_of({0x06, 0x00, 0x00})); // Disconnect with reason 0
    expect_rejected(bytes_of({0x02, 0x00, 0x03, 0x80, 0x07, 0x38, 0x04, 0x3C, 0x30, 0x75, 0, 0}));
}

TEST(ControlMessagesTest, RejectsOutOfRangeStreamParameters) {
    auto narrow = valid_request();
    narrow.width = k_min_stream_dimension - 1;
    expect_rejected(narrow);

    auto huge = valid_request();
    huge.height = k_max_stream_dimension + 1;
    expect_rejected(huge);

    auto still = valid_request();
    still.frame_rate = 0;
    expect_rejected(still);

    auto starved = valid_request();
    starved.bitrate_kbps = k_min_bitrate_kbps - 1;
    expect_rejected(starved);
}

TEST(ControlMessagesTest, RejectsOddStreamStartedDimensions) {
    auto odd = valid_started();
    odd.width = 1919;
    expect_rejected(odd);
}

TEST(ControlMessagesTest, AcceptsBoundaryValues) {
    StreamRequest request = valid_request();
    request.width = k_min_stream_dimension;
    request.height = k_max_stream_dimension;
    request.frame_rate = k_max_frame_rate;
    request.bitrate_kbps = k_max_bitrate_kbps;
    const auto decoded = decode_control_message(encode_control_message(request));
    ASSERT_TRUE(decoded.has_value()) << decoded.error().describe();
}

} // namespace
} // namespace viewport::protocol

#include "protocol/control_messages.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <iterator>
#include <span>
#include <string>
#include <variant>
#include <vector>

#include "protocol/constants.hpp"

namespace viewport::protocol {
namespace {

[[nodiscard]] std::vector<std::byte> bytes_of(std::initializer_list<unsigned> values) {
    std::vector<std::byte> result;
    std::ranges::transform(values, std::back_inserter(result), [](unsigned value) {
        return static_cast<std::byte>(value);
    });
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
        .audio = true,
        .display_scale_percent = 125,
        .full_colour = true,
        .encoder_effort = 6,
        .clipboard = ClipboardMode::Everything,
        .separate_tile_icon = true,
        .send_copies_at_once = true,
    };
}

[[nodiscard]] StreamStarted valid_started() {
    return StreamStarted{
        .codec = Codec::Hevc,
        .width = 1920,
        .height = 1080,
        .frame_rate = 60,
        .bitrate_kbps = 30'000,
        .audio = true,
        .full_colour = true,
    };
}

/// A 3x2 cursor with its hotspot at the bottom right.
[[nodiscard]] CursorShape small_cursor() {
    return CursorShape{
        .width = 3,
        .height = 2,
        .hotspot_x = 2,
        .hotspot_y = 1,
        .has_alpha = true,
        .color = std::vector<std::byte>(std::size_t{24}, std::byte{0x7F}), // 3 x 2 x BGRA
        .mask = std::vector<std::byte>(std::size_t{2}, std::byte{0xE0}),   // 2 rows of 1 byte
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
        small_cursor(),
        LockWorkstation{},
        CursorVisibility{.visible = false},
        ClientStats{.period_ms = 5000, .frames_presented = 300},
        ClipboardChunk{
            .transfer = 3,
            .size = 5,
            .packed_size = 9,
            .offset = 4,
            .data = bytes_of({1, 2, 3}),
        },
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
        0x30, 0x75, 0x00,
        0x00, // 30000 kbps
        0x01, // audio
        0x7D,
        0x00, // zoom 125 %
        0x01, // full colour
        0x06, // encoder effort
        0x02, // shared clipboard: everything
        0x01, // the drop tile gets its own taskbar icon
        0x01, // copied files are sent at once
    });
    EXPECT_EQ(encoded, expected);
}

TEST(ControlMessagesTest, AudioFlagMustBeZeroOrOne) {
    auto request = encode_control_message(valid_request());
    request.at(request.size() - 8) = std::byte{2}; // audio, before the six fields after it
    expect_rejected(request);

    auto started = encode_control_message(valid_started());
    started.at(started.size() - 6) = std::byte{2}; // audio, before full colour and two u16 lengths
    expect_rejected(started);

    StreamStarted silent = valid_started();
    silent.audio = false;
    const auto decoded = decode_control_message(encode_control_message(silent));
    ASSERT_TRUE(decoded.has_value());
    EXPECT_FALSE(std::get<StreamStarted>(*decoded).audio);
}

TEST(ControlMessagesTest, TheComputersNameTravelsWithTheStream) {
    StreamStarted named = valid_started();
    named.computer_name = "OFFICE-PC";
    const auto decoded = decode_control_message(encode_control_message(named));
    ASSERT_TRUE(decoded.has_value()) << decoded.error().describe();
    EXPECT_EQ(std::get<StreamStarted>(*decoded), named);

    named.computer_name.assign(k_max_computer_name_bytes + 50, 'x');
    const auto cut = decode_control_message(encode_control_message(named));
    ASSERT_TRUE(cut.has_value());
    EXPECT_EQ(std::get<StreamStarted>(*cut).computer_name.size(), k_max_computer_name_bytes);
}

TEST(ControlMessagesTest, VideoProblemTravelsWithTheStream) {
    StreamStarted failed = valid_started();
    failed.video_problem =
        "No graphics chip in the host PC can encode video the connecting PC can play.";
    const auto decoded = decode_control_message(encode_control_message(failed));
    ASSERT_TRUE(decoded.has_value()) << decoded.error().describe();
    EXPECT_EQ(std::get<StreamStarted>(*decoded), failed);
}

TEST(ControlMessagesTest, OverlongVideoProblemIsCutAtACharacterBoundary) {
    StreamStarted failed = valid_started();
    // "é" is two bytes in UTF-8; an odd prefix puts the limit inside one of them.
    failed.video_problem = "x";
    for (std::size_t index = 0; index < k_max_video_problem_bytes; ++index) {
        failed.video_problem += "\xC3\xA9";
    }
    const auto decoded = decode_control_message(encode_control_message(failed));
    ASSERT_TRUE(decoded.has_value()) << decoded.error().describe();
    const std::string& problem = std::get<StreamStarted>(*decoded).video_problem;
    EXPECT_EQ(problem.size(), k_max_video_problem_bytes - 1);
    EXPECT_EQ(problem, failed.video_problem.substr(0, k_max_video_problem_bytes - 1));
}

TEST(ControlMessagesTest, RejectsVideoProblemLongerThanTheLimit) {
    auto encoded = encode_control_message(valid_started());
    // Claim one byte more than allowed in the u16 length at the end, and supply it.
    constexpr std::size_t k_claimed = k_max_video_problem_bytes + 1;
    encoded.at(encoded.size() - 4) = static_cast<std::byte>(k_claimed & 0xFFU);
    encoded.at(encoded.size() - 3) = static_cast<std::byte>(k_claimed >> 8U);
    encoded.resize(encoded.size() + k_claimed, std::byte{'x'});
    expect_rejected(encoded);
}

TEST(ControlMessagesTest, CursorCarriesItsScalingWithinRange) {
    CursorShape scaled = small_cursor();
    scaled.dpi = 192;
    const auto decoded = decode_control_message(encode_control_message(scaled));
    ASSERT_TRUE(decoded.has_value()) << decoded.error().describe();
    EXPECT_EQ(std::get<CursorShape>(*decoded).dpi, 192);

    CursorShape too_small = small_cursor();
    too_small.dpi = k_standard_dpi - 1;
    expect_rejected(too_small);
    CursorShape too_large = small_cursor();
    too_large.dpi = k_max_cursor_dpi + 1;
    expect_rejected(too_large);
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

TEST(ControlMessagesTest, StreamRequestMayLeaveTheBitrateToTheHost) {
    auto automatic = valid_request();
    automatic.bitrate_kbps = k_automatic_bitrate;
    const auto decoded = decode_control_message(encode_control_message(automatic));
    ASSERT_TRUE(decoded.has_value()) << decoded.error().describe();
    EXPECT_EQ(std::get<StreamRequest>(*decoded).bitrate_kbps, k_automatic_bitrate);

    auto started = valid_started();
    started.bitrate_kbps = k_automatic_bitrate; // the host must always say what it chose
    expect_rejected(started);
}

TEST(ControlMessagesTest, RejectsOddStreamStartedDimensions) {
    auto odd = valid_started();
    odd.width = 1919;
    expect_rejected(odd);
}

TEST(ControlMessagesTest, ZoomIsZeroOrWithinRange) {
    auto request = valid_request();
    request.display_scale_percent = 0; // leave the PC's screen alone
    EXPECT_TRUE(decode_control_message(encode_control_message(request)).has_value());

    request.display_scale_percent = k_min_display_scale - 1;
    expect_rejected(request);
    request.display_scale_percent = k_max_display_scale + 1;
    expect_rejected(request);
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

TEST(ControlMessagesTest, LargestCursorFitsAndLargerIsRejected) {
    CursorShape cursor{
        .width = k_max_cursor_dimension,
        .height = k_max_cursor_dimension,
        .hotspot_x = 0,
        .hotspot_y = 0,
        .has_alpha = false,
        .color = std::vector<std::byte>(
            std::size_t{k_max_cursor_dimension} * k_max_cursor_dimension * 4
        ),
        .mask = std::vector<std::byte>(
            cursor_mask_stride(k_max_cursor_dimension) * k_max_cursor_dimension
        ),
    };
    const auto bytes = encode_control_message(cursor);
    EXPECT_LE(bytes.size(), k_max_control_message_size);
    EXPECT_TRUE(decode_control_message(bytes).has_value());

    cursor.width = k_max_cursor_dimension + 1;
    cursor.color.resize(std::size_t{cursor.width} * cursor.height * 4);
    cursor.mask.resize(cursor_mask_stride(cursor.width) * cursor.height);
    expect_rejected(cursor);
}

TEST(ControlMessagesTest, RejectsInconsistentCursors) {
    CursorShape outside = small_cursor();
    outside.hotspot_x = 3; // past the right edge
    expect_rejected(outside);

    CursorShape short_color = small_cursor();
    short_color.color.pop_back();
    expect_rejected(short_color);

    CursorShape long_mask = small_cursor();
    long_mask.mask.push_back(std::byte{0}); // shows up as a trailing byte
    expect_rejected(long_mask);

    CursorShape empty = small_cursor();
    empty.width = 0;
    empty.hotspot_x = 0;
    empty.color.clear();
    empty.mask.clear();
    expect_rejected(empty);
}

} // namespace
} // namespace viewport::protocol

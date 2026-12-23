#include "host/ipc/agent_messages.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <span>
#include <string>
#include <variant>
#include <vector>

#include "common/error.hpp"
#include "protocol/control_messages.hpp"
#include "protocol/input_events.hpp"

namespace viewport::host::ipc {
namespace {

[[nodiscard]] StartVideo sample_start() {
    return StartVideo{
        .request_id = 7,
        .request =
            {
                .preference = protocol::CodecPreference::Hevc,
                .decodes_h264 = true,
                .decodes_hevc = true,
                .width = 1920,
                .height = 1080,
                .frame_rate = 60,
                .bitrate_kbps = 0,
                .audio = true,
            },
        .source = {.width = 2560, .height = 1440},
    };
}

[[nodiscard]] protocol::CursorShape sample_shape() {
    return protocol::CursorShape{
        .width = 8,
        .height = 1,
        .hotspot_x = 1,
        .hotspot_y = 0,
        .has_alpha = true,
        .dpi = 192,
        .color = std::vector<std::byte>(32, std::byte{0x5A}),
        .mask = {std::byte{0xF0}},
    };
}

/// Decodes a command that must be valid and must be of type `Command`.
template <typename Command>
[[nodiscard]] Command round_trip(const Command& command) {
    const auto decoded = decode_command(encode_command(command));
    EXPECT_TRUE(decoded.has_value());
    if (!decoded || !std::holds_alternative<Command>(*decoded)) {
        ADD_FAILURE() << "the command did not come back as itself";
        return Command{};
    }
    return std::get<Command>(*decoded);
}

/// Every shortened and every lengthened form of a fixed-size message must be refused.
void expect_exact_size_command(const std::vector<std::byte>& bytes) {
    for (std::size_t size = 0; size < bytes.size(); ++size) {
        EXPECT_FALSE(decode_command(std::span{bytes}.first(size)).has_value()) << size;
    }
    auto longer = bytes;
    longer.push_back(std::byte{0});
    EXPECT_FALSE(decode_command(longer).has_value());
}

TEST(AgentCommandTest, StartVideoRoundTrips) {
    const StartVideo sent = sample_start();
    const StartVideo received = round_trip(sent);
    EXPECT_EQ(received.request_id, sent.request_id);
    EXPECT_EQ(received.request, sent.request);
    EXPECT_EQ(received.source.width, sent.source.width);
    EXPECT_EQ(received.source.height, sent.source.height);
    expect_exact_size_command(encode_command(sent));
}

TEST(AgentCommandTest, NumberedCommandsKeepTheirNumber) {
    EXPECT_EQ(round_trip(StopVideo{.request_id = 1}).request_id, 1U);
    EXPECT_EQ(round_trip(StartAudio{.request_id = 2}).request_id, 2U);
    EXPECT_EQ(round_trip(StopAudio{.request_id = 0xFFFF'FFFFU}).request_id, 0xFFFF'FFFFU);
    expect_exact_size_command(encode_command(StopVideo{.request_id = 1}));
}

TEST(AgentCommandTest, EmptyCommandsRoundTrip) {
    static_cast<void>(round_trip(RequestKeyframe{}));
    static_cast<void>(round_trip(ReleaseInput{}));
    expect_exact_size_command(encode_command(ReleaseInput{}));
}

TEST(AgentCommandTest, InputKeepsItsOrder) {
    const ApplyInput sent{
        .events = {
            protocol::MouseMove{.x = 1, .y = 2},
            protocol::KeyEvent{.scan_code = 0x1D, .extended = true, .pressed = true},
            protocol::MouseWheel{.delta = -120, .horizontal = true},
        },
    };
    EXPECT_EQ(round_trip(sent).events, sent.events);
    expect_exact_size_command(encode_command(sent));
}

TEST(AgentCommandTest, RejectsNoInputTooMuchInputAndUnknownTypes) {
    EXPECT_FALSE(decode_command(encode_command(ApplyInput{})).has_value());
    const ApplyInput flood{
        .events = std::vector<protocol::InputEvent>(
            k_max_input_events + 1, protocol::MouseMove{.x = 0, .y = 0}
        ),
    };
    EXPECT_FALSE(decode_command(encode_command(flood)).has_value());
    const std::array unknown{std::byte{0x7F}};
    const auto decoded = decode_command(unknown);
    ASSERT_FALSE(decoded.has_value());
    EXPECT_EQ(decoded.error().kind(), ErrorKind::Protocol);
}

TEST(AgentCommandTest, RejectsAnEmptyDesktop) {
    StartVideo start = sample_start();
    start.source.width = 0;
    EXPECT_FALSE(decode_command(encode_command(start)).has_value());
}

TEST(AgentEventTest, RepliesRoundTrip) {
    const protocol::StreamStarted stream{
        .codec = protocol::Codec::Hevc,
        .width = 1920,
        .height = 1080,
        .frame_rate = 60,
        .bitrate_kbps = 29'800,
        .audio = false,
        .video_problem = {},
    };
    const Failure failure{
        .kind = ErrorKind::HResult,
        .native_code = -2005270490,
        .message = "device removed",
    };
    const std::array replies{
        Reply{.request_id = 1, .outcome = Done{}},
        Reply{.request_id = 2, .outcome = stream},
        Reply{.request_id = 3, .outcome = failure},
    };
    for (const Reply& reply : replies) {
        const auto bytes = encode_event(reply);
        const auto decoded = decode_event(bytes);
        ASSERT_TRUE(decoded.has_value());
        const auto& received = std::get<Reply>(*decoded);
        EXPECT_EQ(received.request_id, reply.request_id);
        EXPECT_EQ(received.outcome, reply.outcome);
        for (std::size_t size = 0; size < bytes.size(); ++size) {
            EXPECT_FALSE(decode_event(std::span{bytes}.first(size)).has_value()) << size;
        }
    }
}

TEST(AgentEventTest, LongFailureTextIsCut) {
    const Failure failure{.message = std::string(k_max_failure_text_bytes + 10, 'x')};
    const auto bytes = encode_event(Reply{.request_id = 1, .outcome = failure});
    const auto decoded = decode_event(bytes);
    ASSERT_TRUE(decoded.has_value());
    const auto& outcome = std::get<Reply>(*decoded).outcome;
    EXPECT_EQ(std::get<Failure>(outcome).message.size(), k_max_failure_text_bytes);
}

TEST(AgentEventTest, VideoFrameRoundTrips) {
    const std::vector<std::byte> picture(100'000, std::byte{0x42});
    const VideoFrame sent{
        .info = {.frame_number = 9, .capture_time_us = 123'456'789, .keyframe = true},
        .data = picture,
    };
    const auto bytes = encode_event(sent);
    const auto decoded = decode_event(bytes);
    ASSERT_TRUE(decoded.has_value());
    const auto& received = std::get<VideoFrame>(*decoded);
    EXPECT_EQ(received.info.frame_number, 9U);
    EXPECT_EQ(received.info.capture_time_us, 123'456'789U);
    EXPECT_TRUE(received.info.keyframe);
    EXPECT_TRUE(std::ranges::equal(received.data, picture));
}

TEST(AgentEventTest, RejectsAnEmptyFrameAndEmptyOrOversizedSound) {
    EXPECT_FALSE(decode_event(encode_event(VideoFrame{})).has_value());
    EXPECT_FALSE(decode_event(encode_event(AudioPayload{})).has_value());
    const std::vector<std::byte> huge(protocol::k_max_datagram_size + 1);
    EXPECT_FALSE(decode_event(encode_event(AudioPayload{.data = huge})).has_value());
}

TEST(AgentEventTest, PointerChangesRoundTrip) {
    const std::array updates{
        PointerUpdate{.shape = sample_shape(), .visible = std::nullopt},
        PointerUpdate{.shape = std::nullopt, .visible = false},
        PointerUpdate{.shape = sample_shape(), .visible = true},
    };
    for (const PointerUpdate& update : updates) {
        const auto bytes = encode_event(PointerChanged{.update = update});
        const auto decoded = decode_event(bytes);
        ASSERT_TRUE(decoded.has_value());
        const auto& received = std::get<PointerChanged>(*decoded).update;
        EXPECT_EQ(received.shape, update.shape);
        EXPECT_EQ(received.visible, update.visible);
    }
}

TEST(AgentEventTest, RejectsAPointerChangeThatChangesNothing) {
    EXPECT_FALSE(decode_event(encode_event(PointerChanged{})).has_value());
}

} // namespace
} // namespace viewport::host::ipc

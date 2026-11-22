#include "protocol/video_framing.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <random>
#include <vector>

#include "protocol/datagram.hpp"

namespace viewport::protocol {
namespace {

[[nodiscard]] std::vector<std::byte> frame_bytes(std::size_t size, unsigned seed) {
    std::vector<std::byte> bytes(size);
    for (std::size_t index = 0; index < size; ++index) {
        bytes.at(index) = static_cast<std::byte>((index * 7U + seed) & 0xFFU);
    }
    return bytes;
}

[[nodiscard]] FrameInfo info_for(std::uint32_t number, bool keyframe = false) {
    return FrameInfo{
        .frame_number = number,
        .capture_time_us = 1000U + number,
        .encode_duration_us = 3000,
        .keyframe = keyframe,
    };
}

TEST(VideoFramingTest, SmallFrameIsOnePacketAndRoundTrips) {
    const auto data = frame_bytes(500, 1);
    const auto packets = packetize_frame(info_for(7, true), data);
    ASSERT_EQ(packets.size(), 1U);

    FrameReassembler reassembler;
    const auto frame = reassembler.add(packets.front());
    ASSERT_TRUE(frame.has_value());
    EXPECT_EQ(frame->data, data);
    EXPECT_EQ(frame->info.frame_number, 7U);
    EXPECT_TRUE(frame->info.keyframe);
    EXPECT_EQ(frame->info.capture_time_us, 1007U);
}

TEST(VideoFramingTest, PacketsNeverExceedTheDatagramBudget) {
    const auto packets = packetize_frame(info_for(1), frame_bytes(100'000, 2));
    for (const auto& packet : packets) {
        EXPECT_LE(packet.size(), k_max_video_payload + k_video_packet_header_size);
    }
    EXPECT_EQ(packets.size(), (100'000 + k_max_video_payload - 1) / k_max_video_payload);
}

TEST(VideoFramingTest, ShuffledPacketsWithDuplicatesReassembleExactlyOnce) {
    const auto data = frame_bytes(3 * k_max_video_payload, 3); // an exact multiple
    auto packets = packetize_frame(info_for(1), data);
    packets.push_back(packets.at(1)); // duplicate
    // NOLINTNEXTLINE(bugprone-random-generator-seed): a fixed shuffle keeps the test repeatable.
    std::mt19937 random{42};
    std::ranges::shuffle(packets, random);

    FrameReassembler reassembler;
    int delivered = 0;
    for (const auto& packet : packets) {
        if (const auto frame = reassembler.add(packet)) {
            EXPECT_EQ(frame->data, data);
            ++delivered;
        }
    }
    EXPECT_EQ(delivered, 1);
    EXPECT_EQ(reassembler.ignored_packets(), 1U);
}

TEST(VideoFramingTest, NewerFrameMakesAnIncompleteOlderFrameObsolete) {
    const auto old_packets = packetize_frame(info_for(10), frame_bytes(5000, 4));
    const auto new_packets = packetize_frame(info_for(11), frame_bytes(400, 5));
    FrameReassembler reassembler;

    EXPECT_FALSE(reassembler.add(old_packets.at(0)).has_value()); // frame 10 incomplete
    const auto newer = reassembler.add(new_packets.at(0));        // frame 11 complete
    ASSERT_TRUE(newer.has_value());
    EXPECT_EQ(newer->info.frame_number, 11U);

    // Frame 10 was abandoned with 1 of its 4 packets: the other 3 count as lost.
    EXPECT_EQ(reassembler.lost_packets(), 3U);

    for (std::size_t index = 1; index < old_packets.size(); ++index) {
        EXPECT_FALSE(reassembler.add(old_packets.at(index)).has_value()); // late: ignored
    }
    EXPECT_EQ(reassembler.lost_packets(), 3U);
}

TEST(VideoFramingTest, SkippedFramesAreCounted) {
    FrameReassembler reassembler;
    ASSERT_TRUE(reassembler.add(packetize_frame(info_for(1), frame_bytes(10, 0)).front()));
    const auto later = reassembler.add(packetize_frame(info_for(4), frame_bytes(10, 0)).front());
    ASSERT_TRUE(later.has_value());
    EXPECT_EQ(later->frames_skipped, 2U);
}

TEST(VideoFramingTest, FrameNumbersMayWrapAround) {
    FrameReassembler reassembler;
    ASSERT_TRUE(
        reassembler.add(packetize_frame(info_for(0xFFFF'FFFFU), frame_bytes(10, 0)).front())
    );
    const auto wrapped = reassembler.add(packetize_frame(info_for(0), frame_bytes(10, 0)).front());
    ASSERT_TRUE(wrapped.has_value());
    EXPECT_EQ(wrapped->frames_skipped, 0U);
    EXPECT_FALSE(
        reassembler.add(packetize_frame(info_for(0xFFFF'FFFFU), frame_bytes(10, 0)).front())
    );
}

TEST(VideoFramingTest, InconsistentPacketsAreIgnored) {
    FrameReassembler reassembler;
    auto packet = packetize_frame(info_for(1), frame_bytes(2000, 0)).front();
    packet.pop_back(); // first slice now too short for the announced frame size
    EXPECT_FALSE(reassembler.add(packet).has_value());
    EXPECT_FALSE(reassembler.add(std::vector<std::byte>(3)).has_value()); // garbage
    EXPECT_EQ(reassembler.ignored_packets(), 2U);
}

TEST(VideoFramingTest, OnlyAFewFramesAreAssembledAtOnce) {
    FrameReassembler reassembler;
    // Start (but never finish) more frames than allowed in flight.
    for (std::uint32_t number = 1; number <= FrameReassembler::k_max_frames_in_flight + 1;
         ++number) {
        const auto packets = packetize_frame(info_for(number), frame_bytes(3000, number));
        EXPECT_FALSE(reassembler.add(packets.front()).has_value());
    }
    // Frame 1 was evicted, so finishing it is impossible; frame 2 can still complete.
    const auto first = packetize_frame(info_for(1), frame_bytes(3000, 1));
    EXPECT_FALSE(reassembler.add(first.at(1)).has_value());
    const auto second = packetize_frame(info_for(2), frame_bytes(3000, 2));
    EXPECT_FALSE(reassembler.add(second.at(1)).has_value());
    EXPECT_TRUE(reassembler.add(second.at(2)).has_value());
    // Only frame 1 was abandoned (2 of its 3 packets missing); 3..5 are newer and still open.
    EXPECT_EQ(reassembler.lost_packets(), 2U);
}

TEST(VideoFramingTest, CompleteFramesLoseNothing) {
    FrameReassembler reassembler;
    for (std::uint32_t number = 1; number <= 3; ++number) {
        for (const auto& packet : packetize_frame(info_for(number), frame_bytes(3000, number))) {
            static_cast<void>(reassembler.add(packet));
        }
    }
    EXPECT_EQ(reassembler.lost_packets(), 0U);
}

TEST(VideoFramingTest, EmptyOrOversizedFramesAreNotPacketized) {
    EXPECT_TRUE(packetize_frame(info_for(1), {}).empty());
    EXPECT_TRUE(packetize_frame(info_for(1), std::vector<std::byte>(k_max_frame_size + 1)).empty());
}

} // namespace
} // namespace viewport::protocol

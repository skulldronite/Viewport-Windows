#include "client/audio/jitter_buffer.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <span>

#include "protocol/audio_packet.hpp"

namespace viewport::client {
namespace {

using Kind = JitterBuffer::Kind;

/// Builds packets whose frames are one byte: the frame's own sequence number.
class Packets {
public:
    [[nodiscard]] protocol::AudioPacket
    make(std::uint32_t sequence, std::uint8_t burst = 1, bool with_previous = true) {
        auto& storage = m_storage.emplace_back();
        storage.at(0) = static_cast<std::byte>(sequence);
        storage.at(1) = static_cast<std::byte>(sequence - 1);
        return protocol::AudioPacket{
            .sequence = sequence,
            .burst = burst,
            .frame = std::span{storage}.first(1),
            .previous = with_previous && sequence > 0 ? std::span{storage}.subspan(1, 1)
                                                      : std::span<const std::byte>{},
        };
    }

private:
    std::deque<std::array<std::byte, 2>> m_storage; ///< Stable addresses.
};

[[nodiscard]] int frame_number(const JitterBuffer::Next& next) {
    return next.kind == Kind::Frame ? std::to_integer<int>(next.frame.front()) : -1;
}

TEST(JitterBufferTest, StaysSilentUntilTheTargetIsBuffered) {
    JitterBuffer buffer;
    Packets packets;
    EXPECT_EQ(buffer.next().kind, Kind::Silence);
    buffer.push(packets.make(0));
    buffer.push(packets.make(1));
    EXPECT_EQ(buffer.next().kind, Kind::Silence); // 2 of 3 frames
    buffer.push(packets.make(2));
    const auto first = buffer.next();
    EXPECT_EQ(frame_number(first), 0);
    EXPECT_TRUE(first.new_burst);
    const auto second = buffer.next();
    EXPECT_EQ(frame_number(second), 1);
    EXPECT_FALSE(second.new_burst);
    EXPECT_EQ(frame_number(buffer.next()), 2);
}

TEST(JitterBufferTest, ReordersPackets) {
    JitterBuffer buffer;
    Packets packets;
    buffer.push(packets.make(2, 1, false));
    buffer.push(packets.make(0, 1, false));
    buffer.push(packets.make(1, 1, false));
    EXPECT_EQ(frame_number(buffer.next()), 0);
    EXPECT_EQ(frame_number(buffer.next()), 1);
    EXPECT_EQ(frame_number(buffer.next()), 2);
}

TEST(JitterBufferTest, TheNextPacketReplacesASingleLostOne) {
    JitterBuffer buffer;
    Packets packets;
    buffer.push(packets.make(0));
    buffer.push(packets.make(2)); // 1 was lost; 2 carries a copy of it
    buffer.push(packets.make(3));
    EXPECT_EQ(frame_number(buffer.next()), 0);
    EXPECT_EQ(frame_number(buffer.next()), 1);
    EXPECT_EQ(frame_number(buffer.next()), 2);
    EXPECT_EQ(buffer.counters().lost, 0U);
}

TEST(JitterBufferTest, TwoLostPacketsInARowAreConcealed) {
    JitterBuffer buffer;
    Packets packets;
    buffer.push(packets.make(0));
    buffer.push(packets.make(3, 1, false)); // 1 and 2 lost
    buffer.push(packets.make(4, 1, false));
    EXPECT_EQ(frame_number(buffer.next()), 0);
    EXPECT_EQ(buffer.next().kind, Kind::Lost);
    EXPECT_EQ(buffer.next().kind, Kind::Lost);
    EXPECT_EQ(frame_number(buffer.next()), 3);
    EXPECT_EQ(buffer.counters().lost, 2U);
}

TEST(JitterBufferTest, LatePacketsAreDropped) {
    JitterBuffer buffer;
    Packets packets;
    for (std::uint32_t sequence = 0; sequence < 3; ++sequence) {
        buffer.push(packets.make(sequence));
    }
    (void)buffer.next();
    (void)buffer.next();
    buffer.push(packets.make(1, 1, false)); // a duplicate after its turn
    EXPECT_EQ(buffer.counters().late, 1U);
    EXPECT_EQ(frame_number(buffer.next()), 2);
}

TEST(JitterBufferTest, RunningDryFadesOnceThenRaisesTheTarget) {
    JitterBuffer buffer;
    Packets packets;
    for (std::uint32_t sequence = 0; sequence < 3; ++sequence) {
        buffer.push(packets.make(sequence));
    }
    for (int frame = 0; frame < 3; ++frame) {
        (void)buffer.next();
    }
    EXPECT_EQ(buffer.next().kind, Kind::Lost); // one made-up frame to fade out
    EXPECT_EQ(buffer.next().kind, Kind::Silence);
    EXPECT_EQ(buffer.target(), JitterBuffer::k_min_target);

    buffer.push(packets.make(3)); // the burst goes on: the buffer was too small
    EXPECT_EQ(buffer.counters().underruns, 1U);
    EXPECT_EQ(buffer.target(), JitterBuffer::k_min_target + 1);
}

TEST(JitterBufferTest, ACalmStretchLowersTheTargetAgain) {
    JitterBuffer buffer;
    Packets packets;
    std::uint32_t sequence = 0;
    for (; sequence < 3; ++sequence) {
        buffer.push(packets.make(sequence));
    }
    for (int frame = 0; frame < 4; ++frame) {
        (void)buffer.next();
    }
    buffer.push(packets.make(sequence++)); // underrun: target 4
    ASSERT_EQ(buffer.target(), 4U);
    // Keep the buffer topped up for 30 s of playback.
    for (; sequence < 8; ++sequence) {
        buffer.push(packets.make(sequence));
    }
    for (std::uint32_t frame = 0; frame < JitterBuffer::k_calm_frames; ++frame) {
        ASSERT_EQ(buffer.next().kind, Kind::Frame) << frame;
        buffer.push(packets.make(sequence++));
    }
    EXPECT_EQ(buffer.target(), JitterBuffer::k_min_target);
}

TEST(JitterBufferTest, ANewBurstReplacesTheOldOneAndOldPacketsAreIgnored) {
    JitterBuffer buffer;
    Packets packets;
    for (std::uint32_t sequence = 10; sequence < 13; ++sequence) {
        buffer.push(packets.make(sequence, 7));
    }
    (void)buffer.next();
    for (std::uint32_t sequence = 0; sequence < 3; ++sequence) {
        buffer.push(packets.make(sequence, 8));
    }
    buffer.push(packets.make(13, 7)); // a straggler of burst 7
    const auto first = buffer.next();
    EXPECT_EQ(frame_number(first), 0);
    EXPECT_TRUE(first.new_burst);
    EXPECT_EQ(buffer.counters().underruns, 0U);
}

TEST(JitterBufferTest, BurstNumbersWrapAround) {
    JitterBuffer buffer;
    Packets packets;
    buffer.push(packets.make(0, 255));
    buffer.push(packets.make(0, 0)); // 0 comes after 255
    buffer.push(packets.make(1, 0));
    buffer.push(packets.make(2, 0));
    buffer.push(packets.make(1, 255)); // older: ignored
    const auto first = buffer.next();
    EXPECT_EQ(frame_number(first), 0);
    EXPECT_EQ(frame_number(buffer.next()), 1);
    EXPECT_EQ(frame_number(buffer.next()), 2);
}

TEST(JitterBufferTest, DepthCountsFramesWaitingWhilePlaying) {
    JitterBuffer buffer;
    Packets packets;
    EXPECT_EQ(buffer.depth(), 0U);
    for (std::uint32_t sequence = 0; sequence < 5; ++sequence) {
        buffer.push(packets.make(sequence));
    }
    EXPECT_EQ(buffer.depth(), 0U); // not playing yet
    (void)buffer.next();
    EXPECT_EQ(buffer.depth(), 4U);
}

} // namespace
} // namespace viewport::client

#include "protocol/input_sequencing.hpp"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <random>
#include <vector>

#include "protocol/input_events.hpp"
#include "protocol/input_packet.hpp"

namespace viewport::protocol {
namespace {

[[nodiscard]] InputEvent key(std::uint8_t scan_code, bool pressed) {
    return KeyEvent{.scan_code = scan_code, .extended = false, .pressed = pressed};
}

[[nodiscard]] InputEvent move(std::uint16_t x) {
    return MouseMove{.x = x, .y = 0};
}

TEST(InputOutboxTest, EmptyOutboxHasNoPacket) {
    const InputOutbox outbox;
    EXPECT_TRUE(outbox.empty());
    EXPECT_FALSE(outbox.packet().has_value());
}

TEST(InputOutboxTest, PacketRepeatsEveryUnacknowledgedEvent) {
    InputOutbox outbox;
    outbox.push(key(0x1E, true));
    outbox.push(key(0x1E, false));
    const auto first = outbox.packet();
    ASSERT_TRUE(first.has_value());
    EXPECT_EQ(first->first_sequence, 0U);
    EXPECT_EQ(first->events.size(), 2U);

    outbox.push(move(5));
    const auto second = outbox.packet();
    ASSERT_TRUE(second.has_value());
    EXPECT_EQ(second->first_sequence, 0U);
    EXPECT_EQ(second->events.size(), 3U);
}

TEST(InputOutboxTest, AcknowledgementDropsAppliedEvents) {
    InputOutbox outbox;
    for (std::uint8_t code = 1; code <= 5; ++code) {
        outbox.push(key(code, true));
    }
    EXPECT_TRUE(outbox.acknowledge(InputAck{.next_sequence = 3}));
    const auto packet = outbox.packet();
    ASSERT_TRUE(packet.has_value());
    EXPECT_EQ(packet->first_sequence, 3U);
    EXPECT_EQ(packet->events.front(), key(4, true));
    EXPECT_TRUE(outbox.acknowledge(InputAck{.next_sequence = 5}));
    EXPECT_TRUE(outbox.empty());
}

TEST(InputOutboxTest, IgnoresStaleAndImpossibleAcknowledgements) {
    InputOutbox outbox;
    for (std::uint8_t code = 1; code <= 4; ++code) {
        outbox.push(key(code, true));
    }
    ASSERT_TRUE(outbox.acknowledge(InputAck{.next_sequence = 2}));
    EXPECT_FALSE(outbox.acknowledge(InputAck{.next_sequence = 1})); // reordered, older
    EXPECT_FALSE(outbox.acknowledge(InputAck{.next_sequence = 2})); // duplicate
    EXPECT_FALSE(outbox.acknowledge(InputAck{.next_sequence = 9})); // never sent
    EXPECT_EQ(outbox.pending(), 2U);
}

TEST(InputOutboxTest, PacketIsCappedAtTheDatagramLimit) {
    InputOutbox outbox;
    for (std::size_t index = 0; index < k_max_input_events + 10; ++index) {
        outbox.push(move(static_cast<std::uint16_t>(index)));
    }
    const auto packet = outbox.packet();
    ASSERT_TRUE(packet.has_value());
    EXPECT_EQ(packet->events.size(), k_max_input_events);
    EXPECT_EQ(outbox.pending(), k_max_input_events + 10);
}

TEST(InputOutboxTest, WhenFullOnlyTheLatestPositionIsKept) {
    InputOutbox outbox;
    for (std::size_t index = 0; index < InputOutbox::k_capacity; ++index) {
        ASSERT_TRUE(outbox.push(key(1, index % 2 == 0)));
    }
    EXPECT_FALSE(outbox.push(key(2, true)));
    EXPECT_TRUE(outbox.push(move(7)));
    EXPECT_TRUE(outbox.push(move(8)));
    EXPECT_EQ(outbox.pending(), InputOutbox::k_capacity);

    ASSERT_TRUE(outbox.acknowledge(InputAck{.next_sequence = InputOutbox::k_capacity}));
    const auto packet = outbox.packet();
    ASSERT_TRUE(packet.has_value());
    ASSERT_EQ(packet->events.size(), 1U);
    EXPECT_EQ(packet->events.front(), move(8));
}

TEST(InputInboxTest, AppliesEachEventOnceInOrder) {
    InputInbox inbox;
    const InputPacket first{.first_sequence = 0, .events = {key(1, true), key(1, false)}};
    EXPECT_EQ(inbox.accept(first).size(), 2U);
    EXPECT_EQ(inbox.acknowledgement().next_sequence, 2U);
    EXPECT_TRUE(inbox.accept(first).empty()); // duplicate

    const InputPacket overlap{
        .first_sequence = 1,
        .events = {key(1, false), key(2, true), key(2, false)},
    };
    const auto fresh = inbox.accept(overlap);
    ASSERT_EQ(fresh.size(), 2U);
    EXPECT_EQ(fresh.front(), key(2, true));
    EXPECT_EQ(inbox.acknowledgement().next_sequence, 4U);
}

TEST(InputInboxTest, IgnoresPacketsThatSkipAhead) {
    InputInbox inbox;
    const InputPacket gap{.first_sequence = 3, .events = {key(1, true)}};
    EXPECT_TRUE(inbox.accept(gap).empty());
    EXPECT_EQ(inbox.acknowledgement().next_sequence, 0U);
}

/// Lossy, duplicating, reordering link: every event must still arrive exactly once, in order.
TEST(InputSequencingTest, SurvivesLossDuplicationAndReordering) {
    // A fixed seed keeps the test reproducible.
    // NOLINTNEXTLINE(bugprone-random-generator-seed)
    std::mt19937 random{12345};
    std::bernoulli_distribution lost{0.3};
    std::bernoulli_distribution duplicated{0.2};
    InputOutbox outbox;
    InputInbox inbox;
    std::vector<InputEvent> sent;
    std::vector<InputEvent> applied;
    std::vector<InputPacket> in_flight;
    std::optional<InputAck> late_ack;

    constexpr int k_events = 2000;
    for (int index = 0; index < k_events; ++index) {
        const InputEvent event =
            index % 3 == 0 ? move(static_cast<std::uint16_t>(index))
                           : key(static_cast<std::uint8_t>(index % 200 + 1), index % 2 == 0);
        ASSERT_TRUE(outbox.push(event));
        sent.push_back(event);
        if (const auto packet = outbox.packet(); packet && !lost(random)) {
            in_flight.push_back(*packet);
            if (duplicated(random)) {
                in_flight.push_back(*packet);
            }
        }
        // Deliver in reverse order to reorder whatever is in flight.
        while (!in_flight.empty()) {
            const auto fresh = inbox.accept(in_flight.back());
            in_flight.pop_back();
            applied.insert(applied.end(), fresh.begin(), fresh.end());
            if (!lost(random)) {
                if (late_ack) {
                    outbox.acknowledge(*late_ack); // an older acknowledgement arrives late
                }
                late_ack = inbox.acknowledgement();
                outbox.acknowledge(inbox.acknowledgement());
            }
        }
    }
    // Drain: keep resending until everything is acknowledged.
    for (int round = 0; round < 1000 && !outbox.empty(); ++round) {
        const auto fresh = inbox.accept(*outbox.packet());
        applied.insert(applied.end(), fresh.begin(), fresh.end());
        outbox.acknowledge(inbox.acknowledgement());
    }
    EXPECT_TRUE(outbox.empty());
    EXPECT_EQ(applied, sent);
}

} // namespace
} // namespace viewport::protocol

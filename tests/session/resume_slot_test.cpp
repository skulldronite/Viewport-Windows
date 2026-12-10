#include "session/resume_slot.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cstddef>

#include "crypto/credential.hpp"
#include "crypto/secure_channel.hpp"
#include "net/endpoint.hpp"

namespace viewport::session {
namespace {

using namespace std::chrono_literals;
using Clock = ResumeSlot::Clock;

constexpr auto k_grace = 30min;

[[nodiscard]] crypto::Key key_of(std::byte value) {
    crypto::Key key;
    for (auto& byte : key.bytes()) {
        byte = value;
    }
    return key;
}

[[nodiscard]] net::Endpoint laptop() {
    return net::Endpoint{.address = net::Ipv4Address::loopback(), .port = 50'000};
}

TEST(ResumeSlotTest, EmptySlotOffersNothing) {
    const ResumeSlot slot{k_grace};
    const auto now = Clock::now();
    EXPECT_FALSE(slot.active());
    EXPECT_FALSE(slot.waiting());
    EXPECT_FALSE(slot.resume_credential(now).has_value());
}

TEST(ResumeSlotTest, RunningSessionCanBeTakenOverWithItsKey) {
    ResumeSlot slot{k_grace};
    slot.activate(key_of(std::byte{7}), laptop());
    EXPECT_TRUE(slot.active());
    const auto credential = slot.resume_credential(Clock::now());
    ASSERT_TRUE(credential.has_value());
    EXPECT_EQ(credential->kind(), crypto::CredentialKind::Resume);
    const auto expected = key_of(std::byte{7});
    EXPECT_TRUE(std::ranges::equal(credential->bytes(), expected.bytes()));
}

TEST(ResumeSlotTest, LostSessionWaitsForTheGracePeriodThenExpires) {
    ResumeSlot slot{k_grace};
    const auto lost_at = Clock::now();
    slot.activate(key_of(std::byte{1}), laptop());
    slot.suspend(lost_at);
    EXPECT_TRUE(slot.waiting());
    EXPECT_EQ(slot.client(), laptop());

    EXPECT_TRUE(slot.resume_credential(lost_at + 29min).has_value());
    EXPECT_FALSE(slot.expire(lost_at + 29min));
    EXPECT_TRUE(slot.waiting());

    EXPECT_FALSE(slot.resume_credential(lost_at + k_grace).has_value());
    EXPECT_TRUE(slot.expire(lost_at + k_grace));
    EXPECT_FALSE(slot.waiting());
    EXPECT_FALSE(slot.expire(lost_at + k_grace + 1min)); // reported once
}

TEST(ResumeSlotTest, ClearingForgetsTheKeyAtOnce) {
    ResumeSlot slot{k_grace};
    const auto now = Clock::now();
    slot.activate(key_of(std::byte{2}), laptop());
    slot.suspend(now);
    slot.clear();
    EXPECT_FALSE(slot.waiting());
    EXPECT_FALSE(slot.resume_credential(now).has_value());
    EXPECT_FALSE(slot.expire(now + k_grace));
}

TEST(ResumeSlotTest, SuspendOnlyAffectsARunningSession) {
    ResumeSlot slot{k_grace};
    const auto now = Clock::now();
    slot.suspend(now);
    EXPECT_FALSE(slot.waiting());

    slot.activate(key_of(std::byte{3}), laptop());
    slot.suspend(now);
    slot.suspend(now + 20min); // a second report must not extend the deadline
    EXPECT_TRUE(slot.expire(now + k_grace));
}

TEST(ResumeSlotTest, ANewSessionReplacesTheWaitingOne) {
    ResumeSlot slot{k_grace};
    const auto now = Clock::now();
    slot.activate(key_of(std::byte{4}), laptop());
    slot.suspend(now);
    slot.activate(key_of(std::byte{5}), laptop());
    EXPECT_TRUE(slot.active());
    const auto credential = slot.resume_credential(now + 2 * k_grace);
    ASSERT_TRUE(credential.has_value());
    const auto expected = key_of(std::byte{5});
    EXPECT_TRUE(std::ranges::equal(credential->bytes(), expected.bytes()));
}

} // namespace
} // namespace viewport::session

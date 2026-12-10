#include "client/reconnector.hpp"

#include <gtest/gtest.h>

#include <chrono>

#include "common/error.hpp"

namespace viewport::client {
namespace {

using namespace std::chrono_literals;
using Clock = Reconnector::Clock;

constexpr auto k_grace = 30min;

[[nodiscard]] Error unreachable() {
    return Error{ErrorKind::Timeout, "The host did not answer."};
}

TEST(ReconnectorTest, FirstAttemptStartsAtOnce) {
    const auto lost_at = Clock::now();
    const Reconnector plan{lost_at, k_grace};
    EXPECT_EQ(plan.next_attempt(), lost_at);
    EXPECT_EQ(plan.deadline(), lost_at + k_grace);
}

TEST(ReconnectorTest, RetriesEverySecondAtFirstThenEveryFiveSeconds) {
    const auto lost_at = Clock::now();
    Reconnector plan{lost_at, k_grace};

    ASSERT_TRUE(plan.on_failure(unreachable(), lost_at + 10s, lost_at + 10s + 200ms));
    EXPECT_EQ(plan.next_attempt(), lost_at + 11s);

    ASSERT_TRUE(plan.on_failure(unreachable(), lost_at + 40s, lost_at + 40s + 200ms));
    EXPECT_EQ(plan.next_attempt(), lost_at + 45s);
}

TEST(ReconnectorTest, ASlowAttemptIsFollowedWithoutExtraWaiting) {
    const auto lost_at = Clock::now();
    Reconnector plan{lost_at, k_grace};
    // A connect that hung for 3 s: the next one starts as soon as it is noticed.
    ASSERT_TRUE(plan.on_failure(unreachable(), lost_at + 2s, lost_at + 5s));
    EXPECT_EQ(plan.next_attempt(), lost_at + 5s);
}

TEST(ReconnectorTest, GivesUpWhenTheHostStopsWaiting) {
    const auto lost_at = Clock::now();
    Reconnector plan{lost_at, k_grace};
    EXPECT_TRUE(plan.on_failure(unreachable(), lost_at + 29min, lost_at + 29min));
    EXPECT_FALSE(plan.on_failure(unreachable(), lost_at + 29min + 58s, lost_at + 29min + 58s));
}

TEST(ReconnectorTest, FinalAnswersEndTheAttemptsAtOnce) {
    const auto lost_at = Clock::now();
    for (const auto kind :
         {ErrorKind::Refused, ErrorKind::Authentication, ErrorKind::Unsupported}) {
        Reconnector plan{lost_at, k_grace};
        EXPECT_FALSE(plan.on_failure(Error{kind, "no"}, lost_at, lost_at))
            << static_cast<int>(kind);
    }
}

TEST(ReconnectorTest, NetworkTroubleIsWorthRetrying) {
    for (const auto kind :
         {ErrorKind::Timeout, ErrorKind::Closed, ErrorKind::Win32, ErrorKind::Protocol}) {
        EXPECT_TRUE(Reconnector::worth_retrying(Error{kind, "not yet"})) << static_cast<int>(kind);
    }
}

} // namespace
} // namespace viewport::client

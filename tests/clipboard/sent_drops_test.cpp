// Progress and cancelling of what was dragged to the other computer.

#include <gtest/gtest.h>

#include <memory>
#include <vector>

#include "clipboard/local_offer.hpp"
#include "clipboard/sent_drops.hpp"
#include "protocol/bulk_messages.hpp"

namespace viewport::clipboard {
namespace {

constexpr std::uint32_t k_offer = protocol::k_drop_offer_bit | 1U;
constexpr std::uint32_t k_ticket = 7;

class SentDropsTest : public testing::Test {
protected:
    std::vector<SentDrop> m_told;
    SentDrops m_drops{[this](const SentDrop& sent) { m_told.push_back(sent); }};
};

TEST_F(SentDropsTest, TellsProgressAndTheEndOnce) {
    ASSERT_TRUE(m_drops.add(k_offer, k_ticket, std::make_shared<LocalOffer>(), 1000));

    m_drops.served(k_offer, 1); // too little to be worth telling
    m_drops.served(k_offer, 499);
    m_drops.ended(k_offer, protocol::DropOutcome::Saved);
    m_drops.ended(k_offer, protocol::DropOutcome::Failed);
    m_drops.fail_all();

    ASSERT_EQ(m_told.size(), 2U);
    EXPECT_EQ(
        m_told.front(),
        (SentDrop{.ticket = k_ticket, .state = SentState::Sending, .done = 500, .total = 1000})
    );
    EXPECT_EQ(m_told.back().state, SentState::Saved);
}

TEST_F(SentDropsTest, RefusesFetchesOnceCancelled) {
    ASSERT_TRUE(m_drops.add(k_offer, k_ticket, std::make_shared<LocalOffer>(), 1000));

    m_drops.cancel(k_ticket);

    bool cancelled = false;
    EXPECT_NE(m_drops.find(k_offer, cancelled), nullptr);
    EXPECT_TRUE(cancelled);
    ASSERT_EQ(m_told.size(), 1U);
    EXPECT_EQ(m_told.front().state, SentState::Cancelled);
}

TEST_F(SentDropsTest, IsNotOfferedIfCancelledWhileBeingListed) {
    m_drops.cancel(k_ticket);

    EXPECT_FALSE(m_drops.add(k_offer, k_ticket, std::make_shared<LocalOffer>(), 1));
}

TEST_F(SentDropsTest, FailsWhatIsUnderWayWhenTheConnectionGoes) {
    ASSERT_TRUE(m_drops.add(k_offer, k_ticket, std::make_shared<LocalOffer>(), 1));

    m_drops.fail_all();

    ASSERT_EQ(m_told.size(), 1U);
    EXPECT_EQ(m_told.front().state, SentState::Failed);
}

} // namespace
} // namespace viewport::clipboard

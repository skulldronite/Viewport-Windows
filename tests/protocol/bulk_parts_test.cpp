#include "protocol/bulk_parts.hpp"

#include <gtest/gtest.h>

#include <cstddef>
#include <format>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

#include "protocol/bulk_messages.hpp"

namespace viewport::protocol {
namespace {

/// An offer of as many files as one may hold, with names long enough to need parts.
[[nodiscard]] ClipboardOffer largest_offer() {
    ClipboardOffer offer{.id = 9};
    for (std::size_t index = 0; index < k_max_offered_files; ++index) {
        offer.files.push_back({
            .path = std::format("a folder with a longer name\\file number {:07}.bin", index),
            .size = index,
        });
    }
    return offer;
}

TEST(BulkPartsTest, ASmallMessageIsSentAsItIs) {
    const std::vector<std::byte> message(k_bulk_part_size, std::byte{3});
    const auto frames = split_bulk_message(message);
    ASSERT_EQ(frames.size(), 1U);
    EXPECT_EQ(frames.front(), message);
    BulkAssembler assembler;
    const auto taken = assembler.take(frames.front());
    ASSERT_TRUE(taken.has_value());
    EXPECT_EQ(*taken, message);
}

TEST(BulkPartsTest, TheLargestOfferCrossesInPartsWithOtherMessagesBetweenThem) {
    const ClipboardOffer offer = largest_offer();
    const auto message = encode_bulk_message(offer);
    ASSERT_LE(message.size(), k_max_bulk_message_size);
    auto frames = split_bulk_message(message);
    ASSERT_GT(frames.size(), 1U);
    const auto between = encode_bulk_message(ClipboardData{.request = 2});

    BulkAssembler assembler;
    std::optional<std::vector<std::byte>> whole;
    for (auto& frame : frames) {
        const auto other = assembler.take(between);
        ASSERT_TRUE(other.has_value());
        EXPECT_EQ(*other, between);
        ASSERT_FALSE(whole.has_value());
        auto taken = assembler.take(std::move(frame));
        ASSERT_TRUE(taken.has_value());
        whole = std::move(*taken);
    }
    ASSERT_TRUE(whole.has_value());
    const auto decoded = decode_bulk_message(*whole);
    ASSERT_TRUE(decoded.has_value()) << decoded.error().describe();
    EXPECT_EQ(std::get<ClipboardOffer>(*decoded), offer);
}

TEST(BulkPartsTest, MalformedPartsAndMessagesThatGrowTooLargeAreRefused) {
    BulkAssembler assembler;
    EXPECT_FALSE(assembler.take({std::byte{5}, std::byte{1}}).has_value()); // nothing in it
    EXPECT_FALSE(assembler.take({std::byte{5}, std::byte{2}, std::byte{0}}).has_value());

    std::vector<std::byte> part(k_bulk_part_size + 2, std::byte{0});
    part.front() = std::byte{5};
    for (std::size_t held = 0; held + k_bulk_part_size <= k_max_bulk_message_size;
         held += k_bulk_part_size) {
        ASSERT_TRUE(assembler.take(part).has_value());
    }
    EXPECT_FALSE(assembler.take(part).has_value());
}

} // namespace
} // namespace viewport::protocol

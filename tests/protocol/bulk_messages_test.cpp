#include "protocol/bulk_messages.hpp"

#include <gtest/gtest.h>

#include <cstddef>
#include <vector>

namespace viewport::protocol {
namespace {

[[nodiscard]] ClipboardOffer two_files() {
    return ClipboardOffer{
        .id = 4,
        .formats = 0,
        .files = {
            {.path = "folder", .size = 0, .modified = 11, .directory = true},
            {.path = "folder\\a.bin", .size = 5'000'000'000, .modified = 12},
        },
    };
}

void expect_round_trip(const BulkMessage& message) {
    const auto decoded = decode_bulk_message(encode_bulk_message(message));
    ASSERT_TRUE(decoded.has_value()) << decoded.error().describe();
    EXPECT_EQ(*decoded, message);
}

void expect_refused(const BulkMessage& message) {
    EXPECT_FALSE(decode_bulk_message(encode_bulk_message(message)).has_value());
}

TEST(BulkMessagesTest, EveryMessageSurvivesTheRoundTrip) {
    expect_round_trip(two_files());
    expect_round_trip(ClipboardOffer{.id = 5, .formats = format_bit(ClipboardFormat::Html)});
    expect_round_trip(ClipboardOffer{.id = 6});
    expect_round_trip(
        ClipboardFetch{
            .request = 1,
            .offer = 4,
            .kind = FetchKind::File,
            .index = 1,
            .offset = 4'999'999'000,
            .length = k_max_bulk_read,
        }
    );
    expect_round_trip(
        ClipboardData{
            .request = 1,
            .status = FetchStatus::Ok,
            .total = 3,
            .bytes = {std::byte{1}, std::byte{2}, std::byte{3}},
        }
    );
}

TEST(BulkMessagesTest, UnsafeOrImpossibleOffersAreRefused) {
    auto offer = two_files();
    offer.files.at(1).path = R"(folder\..\..\startup.bat)";
    expect_refused(offer);
    offer = two_files();
    offer.files.at(0).size = 1; // a folder has no size
    expect_refused(offer);
    offer = two_files();
    offer.formats = format_bit(ClipboardFormat::Text); // formats or files, not both
    expect_refused(offer);
    expect_refused(ClipboardOffer{.id = 1, .formats = 0x80});
}

TEST(BulkMessagesTest, RequestsOutsideTheLimitsAreRefused) {
    const ClipboardFetch good{.request = 1, .offer = 1, .index = 0, .length = 1};
    auto fetch = good;
    fetch.length = 0;
    expect_refused(fetch);
    fetch = good;
    fetch.length = k_max_bulk_read + 1;
    expect_refused(fetch);
    fetch = good;
    fetch.index = k_clipboard_format_count;
    expect_refused(fetch);
    fetch = good;
    fetch.kind = static_cast<FetchKind>(9);
    expect_refused(fetch);
}

TEST(BulkMessagesTest, DropsSurviveTheRoundTripAndAreChecked) {
    DropOffer drop{.x = 1, .y = 65'535, .offer = two_files()};
    drop.offer.id = k_drop_offer_bit | 4U;
    expect_round_trip(drop);

    auto bad = drop;
    bad.offer.id = 4; // could name a clipboard offer
    expect_refused(bad);
    bad = drop;
    bad.offer.files.clear();
    expect_refused(bad);
    bad = std::move(drop);
    bad.offer.files.at(1).path = R"(C:\evil.exe)";
    expect_refused(bad);
}

TEST(BulkMessagesTest, CutShortOrPaddedMessagesAreRefused) {
    const auto whole = encode_bulk_message(two_files());
    for (std::size_t size = 0; size < whole.size(); ++size) {
        const std::vector<std::byte> part{
            whole.begin(), whole.begin() + static_cast<std::ptrdiff_t>(size)
        };
        EXPECT_FALSE(decode_bulk_message(part).has_value()) << size;
    }
    auto padded = whole;
    padded.push_back(std::byte{0});
    EXPECT_FALSE(decode_bulk_message(padded).has_value());
}

} // namespace
} // namespace viewport::protocol

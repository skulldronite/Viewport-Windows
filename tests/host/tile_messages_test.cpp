// What passes between the "Send To PC" window and the host window, and what the window makes
// of it.

#include <gtest/gtest.h>

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "host/drop/tile_messages.hpp"
#include "host/drop/tile_progress.hpp"

namespace viewport::host::drop {
namespace {

using Paths = std::vector<std::filesystem::path>;

TEST(TileMessagesTest, RoundTrip) {
    const Paths paths{LR"(C:\a\file.txt)", LR"(C:\folder)"};
    constexpr std::uint32_t k_ticket = 0x12345;

    const Request send = read_request(write_send(k_ticket, paths));
    const Request cancel = read_request(write_cancel(k_ticket));

    ASSERT_TRUE(send.send.has_value());
    EXPECT_EQ(send.send->ticket, k_ticket);
    EXPECT_EQ(send.send->paths, paths);
    EXPECT_FALSE(send.cancel.has_value());
    ASSERT_TRUE(cancel.cancel.has_value());
    EXPECT_EQ(cancel.cancel->ticket, k_ticket);
}

TEST(TileMessagesTest, RefusesAnythingElse) {
    const auto neither = [](const std::wstring& message) {
        const Request request = read_request(message);
        return !request.send && !request.cancel;
    };

    EXPECT_TRUE(neither(L""));
    EXPECT_TRUE(neither(write_cancel(0)));
    EXPECT_TRUE(neither(write_cancel(1) + L"x"));
    EXPECT_TRUE(neither(write_send(1, Paths{L"relative"})));
}

TEST(SendingsTest, TakesSavedItemsOffTheListAndKeepsTheOthers) {
    Sendings sendings;
    const std::uint32_t listed = sendings.begin({LR"(C:\a)"}, true);
    const std::uint32_t dragged = sendings.begin({LR"(C:\b)"}, false);
    EXPECT_TRUE(sendings.from_list());

    sendings.update({.ticket = listed, .state = TileState::Sending, .done = 1, .total = 4});
    sendings.update({.ticket = dragged, .state = TileState::Sending, .done = 3, .total = 4});
    EXPECT_DOUBLE_EQ(sendings.fraction(), 0.5);
    EXPECT_EQ(sendings.line(), L"Sending: 4 bytes of 8 bytes");

    EXPECT_EQ(sendings.update({.ticket = listed, .state = TileState::Saved}), Paths{LR"(C:\a)"});
    EXPECT_FALSE(sendings.from_list());
    EXPECT_TRUE(sendings.update({.ticket = dragged, .state = TileState::Cancelled}).empty());
    EXPECT_FALSE(sendings.active());
    EXPECT_EQ(sendings.line(), L"Cancelled.");
}

} // namespace
} // namespace viewport::host::drop

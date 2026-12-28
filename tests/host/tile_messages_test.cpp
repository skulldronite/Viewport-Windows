// What passes between the "Send To PC" window and the host window, and what the window makes
// of it.

#include <gtest/gtest.h>

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "host/drop/close_prompt.hpp"
#include "host/drop/host_messages.hpp"
#include "host/drop/outbox.hpp"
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

TEST(TileMessagesTest, CarriesTheListAndWhetherASendingCameFromIt) {
    const Paths paths{LR"(C:\a)", LR"(C:\b)"};

    const Request listed = read_request(write_send(1, paths, true));
    const Request list = read_request(write_list(paths));
    const Request empty = read_request(write_list(Paths{}));

    ASSERT_TRUE(listed.send.has_value());
    EXPECT_TRUE(listed.send->listed);
    ASSERT_TRUE(list.list.has_value());
    EXPECT_EQ(list.list->paths, paths);
    ASSERT_TRUE(empty.list.has_value());
    EXPECT_TRUE(empty.list->paths.empty());
    EXPECT_FALSE(read_request(write_list(Paths{L"relative"})).list.has_value());
}

TEST(HostMessagesTest, CarriesWhatWasKept) {
    const Restore kept{
        .last_ticket = 7,
        .front = true,
        .list = {LR"(C:\a)", LR"(C:\b)"},
        .sendings = {{.ticket = 7, .listed = true, .done = 2, .total = 9, .paths = {LR"(C:\a)"}}},
    };

    const HostMessage read = read_host_message(write_restore(kept));
    auto cut = write_restore(kept);
    cut.pop_back();

    ASSERT_TRUE(read.restore.has_value());
    EXPECT_EQ(*read.restore, kept);
    EXPECT_FALSE(read_host_message(cut).restore.has_value());
    EXPECT_TRUE(read_host_message(write_front()).front);
}

TEST(OutboxTest, KeepsTheListForTheNextWindowAndDropsWhatWasSavedMeanwhile) {
    Outbox outbox;
    outbox.keep({LR"(C:\a)", LR"(C:\b)", LR"(C:\c)"});
    EXPECT_EQ(outbox.unsent(), 3U);
    EXPECT_FALSE(outbox.sending());

    outbox.begin({.ticket = 4, .listed = true, .paths = {LR"(C:\a)", LR"(C:\b)"}});
    outbox.update({.ticket = 4, .state = TileState::Sending, .done = 1, .total = 2});
    EXPECT_TRUE(outbox.sending());
    EXPECT_EQ(outbox.unsent(), 1U);

    Sendings reopened;
    reopened.restore(outbox.state().last_ticket, outbox.state().sendings);
    EXPECT_EQ(reopened.line(), L"Sending: 1 bytes of 2 bytes");
    EXPECT_TRUE(reopened.from_list());
    EXPECT_EQ(reopened.begin({LR"(C:\d)"}, false), 5U); // no ticket is used twice

    outbox.update({.ticket = 4, .state = TileState::Saved});
    EXPECT_FALSE(outbox.sending());
    EXPECT_EQ(outbox.state().list, Paths{LR"(C:\c)"});
}

TEST(OutboxTest, KeepsWhatWasNotSaved) {
    Outbox outbox;
    outbox.keep({LR"(C:\a)"});
    outbox.begin({.ticket = 1, .listed = true, .paths = {LR"(C:\a)"}});

    outbox.update({.ticket = 1, .state = TileState::Cancelled});

    EXPECT_EQ(outbox.unsent(), 1U);
    EXPECT_EQ(outbox.state().list, Paths{LR"(C:\a)"});
}

TEST(ClosePromptTest, AsksOnlyWhenSomethingWouldBeLeft) {
    EXPECT_FALSE(tile_close_prompt(false, 0).has_value());
    EXPECT_FALSE(host_close_prompt(false, 0).has_value());
}

TEST(ClosePromptTest, CountsWhatHasNotBeenSent) {
    const auto three = tile_close_prompt(false, 3);
    const auto one = tile_close_prompt(false, 1);

    ASSERT_TRUE(three.has_value() && one.has_value());
    EXPECT_EQ(three->headline, L"3 items have not been sent.");
    EXPECT_EQ(
        three->body,
        L"They will stay in the list for when you open this window again. The list is cleared "
        L"when Viewport Host closes."
    );
    EXPECT_EQ(three->keep, L"Keep open");
    EXPECT_EQ(three->close, L"Close");
    EXPECT_EQ(one->headline, L"1 item has not been sent.");
    EXPECT_TRUE(one->body.starts_with(L"It will stay in the list"));
}

TEST(ClosePromptTest, SaysThatASendingStops) {
    const auto alone = tile_close_prompt(true, 0);
    const auto more = tile_close_prompt(true, 3);
    const auto one_more = tile_close_prompt(true, 1);

    ASSERT_TRUE(alone.has_value() && more.has_value() && one_more.has_value());
    EXPECT_EQ(alone->headline, L"A transfer is in progress.");
    EXPECT_EQ(
        alone->body,
        L"Closing this window will stop it. Unfinished items will not reach the other PC."
    );
    EXPECT_EQ(alone->keep, L"Keep sending");
    EXPECT_EQ(alone->close, L"Close and stop");
    EXPECT_EQ(
        more->body, alone->body + L"\n\n3 other items have not been sent and will stay in the list."
    );
    EXPECT_EQ(
        one_more->body,
        alone->body + L"\n\n1 other item has not been sent and will stay in the list."
    );
}

TEST(ClosePromptTest, SaysThatClosingTheHostLosesTheList) {
    const auto unsent = host_close_prompt(false, 2);
    const auto both = host_close_prompt(true, 1);

    ASSERT_TRUE(unsent.has_value() && both.has_value());
    EXPECT_EQ(unsent->headline, L"2 items have not been sent.");
    EXPECT_NE(unsent->body.find(L"clears the list"), std::wstring::npos);
    EXPECT_EQ(unsent->keep, L"Keep open");
    EXPECT_NE(both->body.find(L"is lost"), std::wstring::npos);
    EXPECT_EQ(both->close, L"Close and stop");
}

} // namespace
} // namespace viewport::host::drop

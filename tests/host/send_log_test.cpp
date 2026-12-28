#include "host/drop/send_log.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <vector>

#include "host/drop/host_messages.hpp"
#include "host/drop/log_tree.hpp"
#include "host/drop/tile_messages.hpp"
#include "protocol/bulk_messages.hpp"

namespace viewport::host::drop {
namespace {

[[nodiscard]] std::vector<std::filesystem::path> sent() {
    return {LR"(C:\x\photos)", LR"(C:\x\note.txt)"};
}

/// photos holds a (3 bytes) and old\b (4 bytes); note.txt is 5 bytes.
[[nodiscard]] std::vector<protocol::OfferedFile> listing() {
    return {
        {.path = "photos", .directory = true},
        {.path = "note.txt", .size = 5},
        {.path = "photos\\old", .directory = true},
        {.path = "photos\\a", .size = 3},
        {.path = "photos\\old\\b", .size = 4},
    };
}

TEST(SendLogTest, KeepsNamesUntilTheListingIsKnown) {
    SendLog log;
    log.begin(1, sent(), 100);

    const auto rows = log.top();
    ASSERT_EQ(rows.size(), 2U);
    EXPECT_EQ(rows.at(0).name, L"photos");
    EXPECT_FALSE(rows.at(0).sized);
    EXPECT_EQ(rows.at(0).state, TileState::Sending);
}

TEST(SendLogTest, AddsUpFoldersAndGivesTheirContentWhenAsked) {
    SendLog log;
    log.begin(1, sent(), 100);
    log.listed(1, listing());

    const auto top = log.top();
    ASSERT_EQ(top.size(), 2U);
    EXPECT_TRUE(top.at(0).folder);
    EXPECT_EQ(top.at(0).size, 7U);
    EXPECT_EQ(top.at(0).files, 2U);
    const auto inside = log.children(top.at(0).key);
    ASSERT_EQ(inside.size(), 2U);
    EXPECT_EQ(inside.at(0).name, L"old");
    EXPECT_EQ(inside.at(0).size, 4U);
    EXPECT_EQ(log.children(inside.at(0).key).at(0).name, L"b");
    EXPECT_TRUE(log.children({.sending = 9, .node = 0}).empty());
}

TEST(SendLogTest, ListsAFoldersContentByNameFoldersFirst) {
    SendLog log;
    log.begin(1, sent(), 100);
    log.listed(
        1,
        std::vector<protocol::OfferedFile>{
            {.path = "photos", .directory = true},
            {.path = "photos\\scan10"},
            {.path = "photos\\Scan2"},
            {.path = "photos\\zoo", .directory = true},
        }
    );

    const auto inside = log.children(log.top().at(0).key);
    ASSERT_EQ(inside.size(), 3U);
    EXPECT_EQ(inside.at(0).name, L"zoo");
    EXPECT_EQ(inside.at(1).name, L"Scan2");
    EXPECT_EQ(inside.at(2).name, L"scan10");
}

TEST(SendLogTest, PutsTheLatestFirstAndKeepsHowEachEnded) {
    SendLog log;
    log.begin(1, sent(), 100);
    log.set_state(1, TileState::Saved);
    // A tile started again numbers its sendings from 1 once more.
    log.begin(1, std::vector<std::filesystem::path>{LR"(C:\y\later)"}, 200);
    log.set_state(1, TileState::Cancelled);
    log.set_state(1, TileState::Failed); // an end is not changed

    const auto rows = log.top();
    ASSERT_EQ(rows.size(), 3U);
    EXPECT_EQ(rows.at(0).name, L"later");
    EXPECT_EQ(rows.at(0).state, TileState::Cancelled);
    EXPECT_EQ(rows.at(1).state, TileState::Saved);
}

TEST(HostMessagesTest, CarriesStatusAndRowsAndRefusesWhatIsCutShort) {
    const TileStatus status{.ticket = 7, .state = TileState::Saved, .done = 1, .total = 2};
    EXPECT_EQ(read_host_message(write_status(status)).status, status);

    SendLog log;
    log.begin(1, sent(), 100);
    log.listed(1, listing());
    auto message = write_rows({.folder = {}, .rows = log.top()});
    const auto read = read_host_message(message);
    ASSERT_TRUE(read.log.has_value());
    EXPECT_EQ(read.log->rows, log.top());
    message.pop_back();
    EXPECT_FALSE(read_host_message(message).log.has_value());

    const auto request = read_request(write_log_request(3, k_no_node));
    ASSERT_TRUE(request.log.has_value());
    EXPECT_EQ(request.log->sending, 3U);
    EXPECT_EQ(request.log->node, k_no_node);
}

TEST(LogTreeTest, FoldersStartClosedAndAskForTheirContentOnce) {
    SendLog log;
    log.begin(1, sent(), 100);
    log.listed(1, listing());
    LogTree tree;
    tree.set_top(log.top());
    ASSERT_EQ(tree.shown().size(), 2U);

    EXPECT_FALSE(tree.toggle(1).has_value()); // a file
    const auto wanted = tree.toggle(0);
    ASSERT_TRUE(wanted.has_value());
    tree.set_children(*wanted, log.children(*wanted));
    ASSERT_EQ(tree.shown().size(), 4U);
    EXPECT_EQ(tree.shown().at(1).depth, 1);

    tree.set_top(log.top()); // news leaves it open
    EXPECT_EQ(tree.shown().size(), 4U);
    EXPECT_FALSE(tree.toggle(0).has_value());
    EXPECT_EQ(tree.shown().size(), 2U);
    EXPECT_FALSE(tree.toggle(0).has_value()); // known already
    EXPECT_EQ(tree.shown().size(), 4U);
}

} // namespace
} // namespace viewport::host::drop

// The list of the "Send To PC" window: what is in it, and the sizes it shows.

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <stop_token>
#include <string>
#include <vector>

#include "host/drop/tile_items.hpp"
#include "host/drop/tile_settings.hpp"

namespace viewport::host::drop {
namespace {

TEST(TileItemsTest, KeepsEachItemOnceWhateverTheCase) {
    ItemList list;

    EXPECT_TRUE(list.add(LR"(C:\a\File.txt)"));
    EXPECT_FALSE(list.add(LR"(c:\A\file.TXT)"));
    EXPECT_TRUE(list.add(LR"(C:\a\other.txt)"));
    list.remove(0);

    ASSERT_EQ(list.items().size(), 1U);
    EXPECT_EQ(list.items().front().path, LR"(C:\a\other.txt)");
    EXPECT_TRUE(list.add(LR"(C:\a\File.txt)")); // may come back after it was removed
}

TEST(TileItemsTest, RemovesWhatWasSentAndKeepsWhatCameAfter) {
    ItemList list;
    list.add(LR"(C:\sent.txt)");
    const auto sent = list.paths();
    list.add(LR"(C:\later.txt)");

    list.remove(sent);

    ASSERT_EQ(list.items().size(), 1U);
    EXPECT_EQ(list.items().front().path, LR"(C:\later.txt)");
}

TEST(TileItemsTest, MeasuresFilesAndFolders) {
    const auto folder = std::filesystem::temp_directory_path() / "viewport-tile-items";
    std::filesystem::remove_all(folder);
    std::filesystem::create_directories(folder / "inside" / "deeper");
    std::ofstream{folder / "one.bin", std::ios::binary} << std::string(100, 'a');
    std::ofstream{folder / "inside" / "deeper" / "two.bin", std::ios::binary}
        << std::string(50, 'b');

    EXPECT_EQ(measure(folder, {}), (ItemSize{.bytes = 150, .files = 2, .folder = true}));
    EXPECT_EQ(measure(folder / "one.bin", {}), (ItemSize{.bytes = 100, .files = 1}));
    EXPECT_EQ(measure(folder / "missing", {}), ItemSize{});

    std::filesystem::remove_all(folder);
}

TEST(TileItemsTest, ShowsSizes) {
    EXPECT_EQ(format_size(0), L"0 bytes");
    EXPECT_EQ(format_size(1023), L"1023 bytes");
    EXPECT_EQ(format_size(1536), L"1.5 KB");
    EXPECT_EQ(format_size(std::uint64_t{3} * 1024U * 1024U * 1024U), L"3.0 GB");
    EXPECT_EQ(describe({.path = {}, .size = {}, .measured = false}), L"counting...");
    EXPECT_EQ(
        describe({.path = {}, .size = {.bytes = 10, .files = 1, .folder = true}, .measured = true}),
        L"1 file, 10 bytes"
    );
}

TEST(TileSettingsTest, SendsDraggedFilesAtOnceOnlyOnceAskedTo) {
    const auto folder = std::filesystem::temp_directory_path() / "viewport-tile-settings";
    std::filesystem::remove_all(folder);
    const auto file = folder / "droptile.ini";
    EXPECT_FALSE(load_tile_settings(file).send_dragged_at_once);

    save_tile_settings(file, {.send_dragged_at_once = true});
    EXPECT_TRUE(load_tile_settings(file).send_dragged_at_once);
    save_tile_settings(file, {});
    EXPECT_FALSE(load_tile_settings(file).send_dragged_at_once);

    std::filesystem::remove_all(folder);
}

} // namespace
} // namespace viewport::host::drop

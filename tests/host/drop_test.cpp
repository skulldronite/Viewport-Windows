// Drag and drop on the host: the tile's messages, where a drop lands, and the tile's process.

#include <gtest/gtest.h>

#include <windows.h>

#include <array>

#include <algorithm>

#include <chrono>
#include <filesystem>
#include <string>
#include <vector>

#include "host/drop/drop_destination.hpp"
#include "host/drop/drop_tile.hpp"
#include "host/drop/dropped_paths.hpp"
#include "host/drop/shell_user.hpp"

namespace viewport::host::drop {
namespace {

using Paths = std::vector<std::filesystem::path>;

TEST(DroppedPathsTest, RoundTrip) {
    const Paths paths{LR"(C:\a\file.txt)", LR"(\\server\share\folder)"};

    EXPECT_EQ(read_dropped(write_dropped(paths)), paths);
}

TEST(DroppedPathsTest, RefusesAnythingElse) {
    using std::literals::operator""sv;

    EXPECT_TRUE(read_dropped(L""sv).empty());
    EXPECT_TRUE(read_dropped(L"C:\\unterminated"sv).empty());
    EXPECT_TRUE(read_dropped(L"relative\\path\0"sv).empty());
    EXPECT_TRUE(read_dropped(L"C:\\fine\0\0"sv).empty());
}

TEST(DropDestinationTest, MapsPointerPositionsOntoTheMonitor) {
    const RECT monitor{.left = 0, .top = 0, .right = 2560, .bottom = 1600};

    const POINT first = pointed_pixel(monitor, 0, 0);
    const POINT last = pointed_pixel(monitor, 65'535, 65'535);

    EXPECT_EQ(first.x, 0);
    EXPECT_EQ(first.y, 0);
    EXPECT_EQ(last.x, 2559);
    EXPECT_EQ(last.y, 1599);
}

TEST(DropDestinationTest, GoesIntoAFolderItemAndNothingElse) {
    const auto folder = std::filesystem::temp_directory_path() / "viewport-drop-item";
    std::filesystem::create_directories(folder / "inside");

    EXPECT_EQ(into_item(folder, L"inside"), folder / "inside");
    EXPECT_EQ(into_item(folder, L"missing"), folder);
    EXPECT_EQ(into_item(folder, L".."), folder);
    EXPECT_EQ(into_item(folder, LR"(inside\..)"), folder);
    EXPECT_EQ(into_item(folder, L""), folder);

    std::filesystem::remove_all(folder);
}

/// Tile windows on screen: a running host may be showing one of its own.
[[nodiscard]] std::vector<HWND> tile_windows() {
    std::vector<HWND> found;
    for (HWND window = nullptr;
         (window = FindWindowExW(nullptr, window, L"Viewport.DropTile", nullptr)) != nullptr;) {
        found.push_back(window);
    }
    return found;
}

[[nodiscard]] int tiles() {
    return static_cast<int>(tile_windows().size());
}

[[nodiscard]] bool tiles_become(int wanted) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{10};
    while (std::chrono::steady_clock::now() < deadline) {
        if (tiles() == wanted) {
            return true;
        }
        Sleep(50);
    }
    return false;
}

TEST(DropTileTest, RunsWhileShown) {
    if (!shell_user_token()) {
        GTEST_SKIP() << "no Explorer shell in this session";
    }
    DropTile tile{VIEWPORT_DROP_TILE_PROGRAM, [](std::uint32_t, const Paths&) { return true; }};
    const std::vector<HWND> before = tile_windows();
    const int others = static_cast<int>(before.size());

    const auto shown = tile.show();
    ASSERT_TRUE(shown.has_value()) << shown.error().describe();
    ASSERT_TRUE(tiles_become(others + 1));
    for (HWND window : tile_windows()) {
        if (std::ranges::find(before, window) != before.end()) {
            continue;
        }
        std::array<wchar_t, 32> title{};
        GetWindowTextW(window, title.data(), static_cast<int>(title.size()));
        EXPECT_STREQ(title.data(), L"Send To PC");
        const auto style = static_cast<DWORD>(GetWindowLongPtrW(window, GWL_STYLE));
        const auto extended = static_cast<DWORD>(GetWindowLongPtrW(window, GWL_EXSTYLE));
        EXPECT_NE(style & static_cast<DWORD>(WS_MINIMIZEBOX), 0U);
        EXPECT_EQ(extended & static_cast<DWORD>(WS_EX_TOPMOST), 0U);
        EXPECT_EQ(
            extended & static_cast<DWORD>(WS_EX_TOOLWINDOW), 0U
        ); // it keeps its place on the taskbar
        EXPECT_EQ(GetWindow(window, GW_OWNER), nullptr);
    }
    tile.hide();
    EXPECT_TRUE(tiles_become(others));
}

TEST(DropTileTest, TakesAnIconOfItsOwnWhenAsked) {
    if (!shell_user_token()) {
        GTEST_SKIP() << "no Explorer shell in this session";
    }
    DropTile tile{VIEWPORT_DROP_TILE_PROGRAM, [](std::uint32_t, const Paths&) { return true; }};
    const std::vector<HWND> before = tile_windows();
    const int others = static_cast<int>(before.size());
    const auto new_tile = [&before] -> HWND {
        for (HWND window : tile_windows()) {
            if (std::ranges::find(before, window) == before.end()) {
                return window;
            }
        }
        return nullptr;
    };

    for (const bool own : {false, true}) {
        const auto shown = tile.show(own);
        ASSERT_TRUE(shown.has_value()) << shown.error().describe();
        ASSERT_TRUE(tiles_become(others + 1));
        // Only a window with an icon of its own has one set on it; the other uses its class's.
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{5};
        while (IsWindowVisible(new_tile()) == FALSE
               && std::chrono::steady_clock::now() < deadline) {
            Sleep(50);
        }
        Sleep(200);
        EXPECT_EQ(SendMessageW(new_tile(), WM_GETICON, ICON_BIG, 0) != 0, own);
    }
    tile.hide();
    EXPECT_TRUE(tiles_become(others));
}

} // namespace
} // namespace viewport::host::drop

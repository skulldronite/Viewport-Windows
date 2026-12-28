// Closing windows shown over one another gives each owner the activation back.

#include <windows.h>

#include <gtest/gtest.h>

#include "ui/modal.hpp"

namespace viewport::ui {
namespace {

[[nodiscard]] HWND make_window(HWND owner) {
    return CreateWindowExW(
        0,
        L"STATIC",
        L"modal test",
        WS_OVERLAPPEDWINDOW,
        0,
        0,
        200,
        100,
        owner,
        nullptr,
        GetModuleHandleW(nullptr),
        nullptr
    );
}

/// What closing each window left: the window active then, and whether its owner took input.
struct Closed {
    HWND active = nullptr;
    bool owner_enabled = false;
};

[[nodiscard]] Closed close_and_look(HWND window, HWND owner) {
    close_modal(window);
    return {.active = GetActiveWindow(), .owner_enabled = IsWindowEnabled(owner) != FALSE};
}

TEST(ModalTest, EachClosedWindowHandsActivationToItsOwner) {
    HWND main = make_window(nullptr);
    ASSERT_NE(main, nullptr);
    ShowWindow(main, SW_SHOW);
    HWND about = make_window(main);
    ShowWindow(about, SW_SHOW);
    HWND licenses = make_window(about);
    ShowWindow(licenses, SW_SHOW);
    // As Windows may leave it: something else than the owner comes next in line.
    HWND other = make_window(nullptr);
    ShowWindow(other, SW_SHOWNOACTIVATE);
    SetActiveWindow(licenses);

    const Closed first = close_and_look(licenses, about);
    EXPECT_EQ(first.active, about);
    EXPECT_TRUE(first.owner_enabled);
    const Closed second = close_and_look(about, main);
    EXPECT_EQ(second.active, main);
    EXPECT_TRUE(second.owner_enabled);

    DestroyWindow(other);
    DestroyWindow(main);
}

} // namespace
} // namespace viewport::ui

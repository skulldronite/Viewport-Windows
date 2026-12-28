// A window keeps a size that suits its DPI, whatever rectangle Windows suggests.

#include <windows.h>

#include <gtest/gtest.h>

#include <bit>
#include <optional>

#include "ui/window.hpp"

namespace viewport::ui {
namespace {

constexpr int k_width = 200;
constexpr int k_height = 100;

/// Without a frame, so that the window's size is its client area's at any DPI.
class Popup final : public Window {
public:
    [[nodiscard]] bool create() {
        return create_window({
                                 .class_name = L"Viewport.SizeTest",
                                 .title = L"size test",
                                 .style = WS_POPUP,
                                 .width_dips = k_width,
                                 .height_dips = k_height,
                                 .keeps_size = true,
                             })
            .has_value();
    }

    [[nodiscard]] SIZE size() const {
        RECT area{};
        GetWindowRect(handle(), &area);
        return {.cx = area.right - area.left, .cy = area.bottom - area.top};
    }

    void resize(int width, int height) const {
        SetWindowPos(handle(), nullptr, 0, 0, width, height, SWP_NOMOVE | SWP_NOZORDER);
    }

    void change_dpi(UINT to) const {
        const RECT suggested{.left = 10, .top = 10, .right = 17, .bottom = 19}; // nonsense
        SendMessageW(
            handle(), WM_DPICHANGED, MAKEWPARAM(to, to), std::bit_cast<LPARAM>(&suggested)
        );
    }

    int rescaled = 0;

protected:
    std::optional<LRESULT> on_message(UINT /*message*/, WPARAM /*w*/, LPARAM /*l*/) override {
        return std::nullopt;
    }
    void on_scale_changed() override { ++rescaled; }
};

void expect_size(const Popup& window, int width, int height) {
    EXPECT_EQ(window.size().cx, width);
    EXPECT_EQ(window.size().cy, height);
}

TEST(SizeKeeperTest, SizesFromTheDesignNotTheSuggestedRectangle) {
    Popup window;
    ASSERT_TRUE(window.create());
    const int dpi = static_cast<int>(GetDpiForWindow(window.handle()));
    window.change_dpi(144);
    expect_size(window, k_width * 3 / 2, k_height * 3 / 2);
    window.change_dpi(96);
    expect_size(window, k_width, k_height);
    EXPECT_EQ(window.rescaled, 2);
    EXPECT_GT(dpi, 0);
}

TEST(SizeKeeperTest, KeepsASizeTheUserChoseScaled) {
    Popup window;
    ASSERT_TRUE(window.create());
    const int dpi = static_cast<int>(GetDpiForWindow(window.handle()));
    SendMessageW(window.handle(), WM_ENTERSIZEMOVE, 0, 0);
    window.resize(MulDiv(300, dpi, 96), MulDiv(150, dpi, 96));
    SendMessageW(window.handle(), WM_EXITSIZEMOVE, 0, 0);
    window.change_dpi(192);
    expect_size(window, 600, 300);
}

TEST(SizeKeeperTest, SizesAMinimisedWindowForWhenItIsRestored) {
    Popup window;
    ASSERT_TRUE(window.create());
    ShowWindow(window.handle(), SW_SHOWMINNOACTIVE);
    window.change_dpi(192);
    WINDOWPLACEMENT placement{};
    placement.length = sizeof(placement);
    ASSERT_NE(GetWindowPlacement(window.handle(), &placement), FALSE);
    const RECT& normal = placement.rcNormalPosition;
    EXPECT_EQ(normal.right - normal.left, k_width * 2);
    EXPECT_EQ(normal.bottom - normal.top, k_height * 2);
}

} // namespace
} // namespace viewport::ui

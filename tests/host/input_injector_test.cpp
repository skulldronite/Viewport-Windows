// The injector's translation to SendInput records and its stuck-key safety, with a fake sender:
// nothing is injected into the machine running the tests.

#include "host/input/input_injector.hpp"

#include <windows.h>

#include <gtest/gtest.h>

#include <span>
#include <thread>
#include <vector>

#include "host/system/input_desktop.hpp"
#include "protocol/input_events.hpp"

// INPUT is a C union; the tests read the member matching each record's type.
// NOLINTBEGIN(cppcoreguidelines-pro-type-union-access)

namespace viewport::host {
namespace {

/// One 1920x1080 monitor to the right of a 2560x1440 primary at (0,0).
const DesktopGeometry k_desktop{
    .captured = RECT{.left = 0, .top = 0, .right = 2560, .bottom = 1440},
    .virtual_desktop = RECT{.left = 0, .top = 0, .right = 4480, .bottom = 1440},
};

class InputInjectorTest : public ::testing::Test {
protected:
    InputInjector m_injector{
        [this](std::span<INPUT> inputs) {
            m_sent.insert(m_sent.end(), inputs.begin(), inputs.end());
            return static_cast<UINT>(inputs.size());
        },
        [] { return k_desktop; },
    };
    std::vector<INPUT> m_sent;
};

TEST(InputTranslationTest, KeysUseScanCodes) {
    const INPUT down = to_native_input(
        protocol::KeyEvent{.scan_code = 0x1E, .extended = false, .pressed = true}, k_desktop
    );
    EXPECT_EQ(down.type, static_cast<DWORD>(INPUT_KEYBOARD));
    EXPECT_EQ(down.ki.wScan, 0x1E);
    EXPECT_EQ(down.ki.wVk, 0);
    EXPECT_EQ(down.ki.dwFlags, static_cast<DWORD>(KEYEVENTF_SCANCODE));

    const INPUT up = to_native_input(
        protocol::KeyEvent{.scan_code = 0x5B, .extended = true, .pressed = false}, k_desktop
    );
    EXPECT_EQ(
        up.ki.dwFlags,
        static_cast<DWORD>(KEYEVENTF_SCANCODE) | static_cast<DWORD>(KEYEVENTF_EXTENDEDKEY)
            | static_cast<DWORD>(KEYEVENTF_KEYUP)
    );
}

TEST(InputTranslationTest, PauseAndNumLockUseVirtualKeys) {
    const INPUT pause = to_native_input(
        protocol::KeyEvent{.scan_code = 0x45, .extended = false, .pressed = true}, k_desktop
    );
    EXPECT_EQ(pause.ki.wVk, VK_PAUSE);
    EXPECT_EQ(pause.ki.dwFlags & static_cast<DWORD>(KEYEVENTF_SCANCODE), 0U);
    const INPUT num_lock = to_native_input(
        protocol::KeyEvent{.scan_code = 0x45, .extended = true, .pressed = true}, k_desktop
    );
    EXPECT_EQ(num_lock.ki.wVk, VK_NUMLOCK);
}

TEST(InputTranslationTest, PositionsMapFromTheCapturedMonitorToTheVirtualDesktop) {
    const INPUT corner = to_native_input(protocol::MouseMove{.x = 65535, .y = 65535}, k_desktop);
    EXPECT_EQ(corner.type, static_cast<DWORD>(INPUT_MOUSE));
    // The primary's right edge (pixel 2559) is just over half way across the 4480-pixel desktop.
    EXPECT_NEAR(corner.mi.dx, MulDiv(2559, 65535, 4479), 1);
    EXPECT_EQ(corner.mi.dy, 65535);
    EXPECT_NE(corner.mi.dwFlags & static_cast<DWORD>(MOUSEEVENTF_VIRTUALDESK), 0U);
    EXPECT_NE(corner.mi.dwFlags & static_cast<DWORD>(MOUSEEVENTF_ABSOLUTE), 0U);

    const INPUT origin = to_native_input(protocol::MouseMove{.x = 0, .y = 0}, k_desktop);
    EXPECT_EQ(origin.mi.dx, 0);
    EXPECT_EQ(origin.mi.dy, 0);
}

TEST(InputTranslationTest, WheelKeepsItsSignAndButtonsTheirIdentity) {
    const INPUT wheel =
        to_native_input(protocol::MouseWheel{.delta = -40, .horizontal = true}, k_desktop);
    EXPECT_EQ(wheel.mi.dwFlags, static_cast<DWORD>(MOUSEEVENTF_HWHEEL));
    EXPECT_EQ(static_cast<int>(wheel.mi.mouseData), -40);

    const INPUT x2 = to_native_input(
        protocol::MouseButtonEvent{.button = protocol::MouseButton::X2, .pressed = false}, k_desktop
    );
    EXPECT_EQ(x2.mi.dwFlags, static_cast<DWORD>(MOUSEEVENTF_XUP));
    EXPECT_EQ(x2.mi.mouseData, static_cast<DWORD>(XBUTTON2));
}

TEST_F(InputInjectorTest, OneBatchPerApplyInOrder) {
    const std::vector<protocol::InputEvent> events{
        protocol::MouseMove{.x = 1, .y = 1},
        protocol::MouseButtonEvent{.button = protocol::MouseButton::Left, .pressed = true},
    };
    m_injector.apply(events);
    ASSERT_EQ(m_sent.size(), 2U);
    EXPECT_NE(m_sent.at(0).mi.dwFlags & static_cast<DWORD>(MOUSEEVENTF_MOVE), 0U);
    EXPECT_EQ(m_sent.at(1).mi.dwFlags, static_cast<DWORD>(MOUSEEVENTF_LEFTDOWN));
}

TEST_F(InputInjectorTest, ReleaseAllLiftsOnlyWhatIsHeld) {
    const std::vector<protocol::InputEvent> events{
        protocol::KeyEvent{.scan_code = 0x1D, .extended = false, .pressed = true},  // Ctrl down
        protocol::KeyEvent{.scan_code = 0x1E, .extended = false, .pressed = true},  // A down
        protocol::KeyEvent{.scan_code = 0x1E, .extended = false, .pressed = false}, // A up
        protocol::MouseButtonEvent{.button = protocol::MouseButton::Right, .pressed = true},
    };
    m_injector.apply(events);
    m_sent.clear();

    m_injector.release_all();
    ASSERT_EQ(m_sent.size(), 2U);
    EXPECT_EQ(m_sent.at(0).ki.wScan, 0x1D);
    EXPECT_NE(m_sent.at(0).ki.dwFlags & static_cast<DWORD>(KEYEVENTF_KEYUP), 0U);
    EXPECT_EQ(m_sent.at(1).mi.dwFlags, static_cast<DWORD>(MOUSEEVENTF_RIGHTUP));

    m_sent.clear();
    m_injector.release_all(); // nothing left to release
    EXPECT_TRUE(m_sent.empty());
}

TEST(InputDesktopTest, ATestThreadIsAlreadyOnTheInputDesktop) {
    // Nothing to move to, and asking again changes nothing.
    std::jthread{[] {
        EXPECT_FALSE(follow_input_desktop());
        EXPECT_FALSE(follow_input_desktop());
    }}.join();
}

} // namespace
} // namespace viewport::host

// NOLINTEND(cppcoreguidelines-pro-type-union-access)

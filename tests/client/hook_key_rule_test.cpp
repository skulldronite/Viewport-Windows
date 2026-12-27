#include "client/input/hook_key_rule.hpp"

#include <gtest/gtest.h>

#include <set>

namespace viewport::client {
namespace {

// Key names for the scenarios; the values only need to differ.
constexpr int k_ctrl = 1;
constexpr int k_alt = 2;
constexpr int k_enter = 3;
constexpr int k_tab = 4;
constexpr int k_letter_a = 5;

/// Windows' view of the keyboard: which keys it counts as down from the events it was shown.
class SimulatedWindows {
public:
    void see(int key, bool pressed) {
        if (pressed) {
            m_held.insert(key);
        } else {
            m_held.erase(key);
        }
        ++m_events_seen;
    }

    [[nodiscard]] bool holds(int key) const { return m_held.contains(key); }
    [[nodiscard]] bool holds_nothing() const { return m_held.empty(); }
    [[nodiscard]] int events_seen() const { return m_events_seen; }

private:
    std::set<int> m_held;
    int m_events_seen = 0;
};

/// The full-screen hook in front of SimulatedWindows, applying hook_swallows to every event.
class SimulatedHook {
public:
    explicit SimulatedHook(SimulatedWindows& windows) : m_windows{&windows} {}

    void set_window_in_front(bool in_front) { m_in_front = in_front; }

    /// Returns true if the hook swallowed the event.
    bool key(int code, bool pressed) {
        const bool swallowed = hook_swallows(
            HookKey{
                .pressed = pressed,
                .window_in_front = m_in_front,
                .windows_holds_key = m_windows->holds(code),
            }
        );
        if (!swallowed) {
            m_windows->see(code, pressed);
        }
        return swallowed;
    }

private:
    SimulatedWindows* m_windows;
    bool m_in_front = true;
};

constexpr bool k_press = true;
constexpr bool k_release = false;

TEST(HookKeyRuleTest, PressesAreSwallowedOnlyWhileTheStreamIsInFront) {
    EXPECT_TRUE(
        hook_swallows(HookKey{.pressed = true, .window_in_front = true, .windows_holds_key = false})
    );
    EXPECT_FALSE(hook_swallows(
        HookKey{.pressed = true, .window_in_front = false, .windows_holds_key = false}
    ));
}

TEST(HookKeyRuleTest, ReleasesReachWindowsExactlyWhenWindowsHoldsTheKey) {
    for (const bool in_front : {true, false}) {
        EXPECT_FALSE(hook_swallows(
            HookKey{.pressed = false, .window_in_front = in_front, .windows_holds_key = true}
        ));
        EXPECT_TRUE(hook_swallows(
            HookKey{.pressed = false, .window_in_front = in_front, .windows_holds_key = false}
        ));
    }
}

// The reported bug: enter full screen with Ctrl+Alt+Enter, then the host ends the session.
TEST(HookKeyRuleTest, ModifiersHeldWhenFullScreenStartsAreNotLeftStuck) {
    SimulatedWindows windows;
    windows.see(k_ctrl, k_press); // before the hook: Windows sees Ctrl+Alt+Enter
    windows.see(k_alt, k_press);
    windows.see(k_enter, k_press);

    SimulatedHook hook{windows}; // full screen starts
    EXPECT_FALSE(hook.key(k_enter, k_release));
    EXPECT_FALSE(hook.key(k_ctrl, k_release));
    EXPECT_FALSE(hook.key(k_alt, k_release));
    // The host ends the session: the hook is gone without any further key.
    EXPECT_TRUE(windows.holds_nothing());
}

TEST(HookKeyRuleTest, AutoRepeatOfAKeyHeldBeforeTheHookDoesNotStrandItsRelease) {
    SimulatedWindows windows;
    windows.see(k_ctrl, k_press);

    SimulatedHook hook{windows};
    EXPECT_TRUE(hook.key(k_ctrl, k_press)); // repeats: Windows already holds Ctrl
    EXPECT_TRUE(hook.key(k_ctrl, k_press));
    EXPECT_FALSE(hook.key(k_ctrl, k_release));
    EXPECT_TRUE(windows.holds_nothing());
}

TEST(HookKeyRuleTest, KeysTypedInFullScreenNeverReachWindows) {
    SimulatedWindows windows;
    SimulatedHook hook{windows};
    EXPECT_TRUE(hook.key(k_letter_a, k_press));
    EXPECT_TRUE(hook.key(k_letter_a, k_press));
    EXPECT_TRUE(hook.key(k_letter_a, k_release));
    EXPECT_EQ(windows.events_seen(), 0);
}

TEST(HookKeyRuleTest, AltTabInFullScreenStaysWithTheHost) {
    SimulatedWindows windows;
    SimulatedHook hook{windows};
    EXPECT_TRUE(hook.key(k_alt, k_press));
    EXPECT_TRUE(hook.key(k_tab, k_press));
    EXPECT_TRUE(hook.key(k_tab, k_release));
    EXPECT_TRUE(hook.key(k_alt, k_release));
    EXPECT_EQ(windows.events_seen(), 0);
}

TEST(HookKeyRuleTest, LeavingFullScreenWithCtrlAltEnterLeavesNothingHeld) {
    SimulatedWindows windows;
    {
        SimulatedHook hook{windows};
        EXPECT_TRUE(hook.key(k_ctrl, k_press));
        EXPECT_TRUE(hook.key(k_alt, k_press));
        EXPECT_TRUE(hook.key(k_enter, k_press));
    } // full screen ends: the hook is removed, the releases reach Windows directly
    windows.see(k_enter, k_release);
    windows.see(k_alt, k_release);
    windows.see(k_ctrl, k_release);
    EXPECT_TRUE(windows.holds_nothing());
}

TEST(HookKeyRuleTest, KeyHeldWhileTheStreamLosesTheFrontIsReleasedInWindows) {
    SimulatedWindows windows;
    SimulatedHook hook{windows};
    EXPECT_TRUE(hook.key(k_letter_a, k_press)); // the host gets it
    hook.set_window_in_front(false);
    EXPECT_FALSE(hook.key(k_letter_a, k_press)); // an auto-repeat now goes to the new window
    EXPECT_FALSE(hook.key(k_letter_a, k_release));
    EXPECT_TRUE(windows.holds_nothing());
}

TEST(HookKeyRuleTest, KeysForAnotherWindowPassThroughUntouched) {
    SimulatedWindows windows;
    SimulatedHook hook{windows};
    hook.set_window_in_front(false);
    EXPECT_FALSE(hook.key(k_letter_a, k_press));
    EXPECT_FALSE(hook.key(k_letter_a, k_release));
    EXPECT_EQ(windows.events_seen(), 2);
    EXPECT_TRUE(windows.holds_nothing());
}

} // namespace
} // namespace viewport::client

// Which key events the full-screen keyboard hook may hide from Windows on this laptop.
//
// In full screen the hook swallows keys so that Windows here never acts on them (Win, Alt+Tab and
// the rest go to the host instead). Windows keeps track of which keys are down from the presses
// and releases it is shown, so swallowing must stay balanced: if Windows saw a key go down, it
// must also see that key come up, or it believes the key is held long after the hook is gone.
//
// That is what used to happen: Ctrl+Alt+Enter enters full screen, so Windows saw Ctrl and Alt go
// down before the hook existed, and the hook then swallowed their releases. Leaving full screen
// with Ctrl+Alt+Enter happened to repair it, but when the host ended the session the hook simply
// went away, Ctrl and Alt stayed "held" on the laptop, and every click and key that followed
// became Ctrl+Alt+click or Ctrl+Alt+key.
//
// The rule:
// - A press (or auto-repeat) is swallowed only while the stream window is in front.
// - A release is swallowed only if Windows does not count the key as down, that is, only if
//   Windows never saw it pressed. Every release of a key Windows holds reaches Windows.
// Windows' own key state answers "does Windows hold it", so the rule needs no memory of its own
// and stays right for keys pressed before the hook was installed.

#pragma once

namespace viewport::client {

/// One key event as the hook sees it.
struct HookKey {
    bool pressed = false;           ///< A press or auto-repeat; false for a release.
    bool window_in_front = false;   ///< The stream window is the foreground window.
    bool windows_holds_key = false; ///< Windows counts this key as down (it saw the press).
};

/// True: the hook swallows the event; false: Windows sees it.
[[nodiscard]] constexpr bool hook_swallows(const HookKey& key) noexcept {
    if (key.pressed) {
        return key.window_in_front;
    }
    return !key.windows_holds_key;
}

} // namespace viewport::client

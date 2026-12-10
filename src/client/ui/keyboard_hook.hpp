// A low-level keyboard hook (WH_KEYBOARD_LL) for full screen.
//
// Windows acts on some keys before any window sees them: Win, Alt+Tab, Ctrl+Esc, Print Screen.
// While the stream is full screen, the hook hands every key event to a handler first, which
// swallows what belongs to the host (see client/input/hook_key_rule.hpp), so those combinations
// reach the host instead of the laptop. Ctrl+Alt+Del cannot be hooked by design and always stays
// with the laptop.
//
// The hook runs on the thread that installed it, inside that thread's message loop, and must
// return quickly (Windows drops slow hooks). Only one may be installed at a time.

#pragma once

#include <windows.h>

#include <wil/resource.h>

#include <functional>
#include <memory>

#include "common/error.hpp"

namespace viewport::client {

class KeyboardHook {
public:
    /// Called for every key event while installed; returns true to swallow the key (Windows
    /// and other applications do not see it).
    using Handler = std::function<bool(const KBDLLHOOKSTRUCT& key)>;

    [[nodiscard]] static Result<std::unique_ptr<KeyboardHook>> install(Handler handler);

    KeyboardHook(const KeyboardHook&) = delete;
    KeyboardHook& operator=(const KeyboardHook&) = delete;
    KeyboardHook(KeyboardHook&&) = delete;
    KeyboardHook& operator=(KeyboardHook&&) = delete;
    ~KeyboardHook();

private:
    explicit KeyboardHook(Handler handler);

    static LRESULT CALLBACK procedure(int code, WPARAM wparam, LPARAM lparam);

    Handler m_handler;
    wil::unique_hhook m_hook;
};

} // namespace viewport::client

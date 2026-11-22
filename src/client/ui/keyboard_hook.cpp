#include "client/ui/keyboard_hook.hpp"

#include <windows.h>

#include <exception>
#include <memory>
#include <utility>

#include "common/error.hpp"
#include "common/log.hpp"

namespace viewport::client {

namespace {

/// The installed hook. Only touched on the installing thread (the hook procedure runs there).
KeyboardHook* g_active = nullptr; // NOLINT(cppcoreguidelines-avoid-non-const-global-variables)

} // namespace

KeyboardHook::KeyboardHook(Handler handler) : m_handler{std::move(handler)} {}

Result<std::unique_ptr<KeyboardHook>> KeyboardHook::install(Handler handler) {
    if (g_active != nullptr) {
        return make_unexpected(ErrorKind::Internal, "a keyboard hook is already installed");
    }
    // Private constructor, so std::make_unique cannot be used.
    std::unique_ptr<KeyboardHook> hook{new KeyboardHook{std::move(handler)}};
    g_active = hook.get();
    hook->m_hook.reset(
        SetWindowsHookExW(WH_KEYBOARD_LL, &KeyboardHook::procedure, GetModuleHandleW(nullptr), 0)
    );
    if (!hook->m_hook) {
        g_active = nullptr;
        return std::unexpected{last_win32_error("SetWindowsHookExW")};
    }
    return hook;
}

KeyboardHook::~KeyboardHook() {
    m_hook.reset();
    if (g_active == this) {
        g_active = nullptr;
    }
}

LRESULT CALLBACK KeyboardHook::procedure(int code, WPARAM wparam, LPARAM lparam) {
    if (code == HC_ACTION && g_active != nullptr && g_active->m_handler) {
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast,performance-no-int-to-ptr)
        const auto* key = reinterpret_cast<const KBDLLHOOKSTRUCT*>(lparam);
        try {
            if (g_active->m_handler(*key)) {
                return 1;
            }
        } catch (const std::exception& failure) {
            log::error("keyboard hook handler failed: {}", failure.what());
        }
    }
    return CallNextHookEx(nullptr, code, wparam, lparam);
}

} // namespace viewport::client

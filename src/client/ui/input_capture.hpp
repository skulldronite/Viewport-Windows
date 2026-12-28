// Turns the stream window's keyboard and mouse messages into input events for the host.
//
// Keys go by scan code, including Alt combinations (which therefore never open the window's menu
// or close it with Alt+F4: those reach the host, as they would at its own keyboard). The mouse is
// mapped through the letterboxed picture; while a button is held the window captures the mouse,
// so drags that leave the window keep going, pinned to the picture's edge. Everything held is
// released when the window loses focus, so no key or button stays down on the host.
//
// Ctrl+Alt+Enter is kept local: it toggles full screen. So are the volume keys while the PC's
// sound plays here (see client/input/local_keys.hpp).

#pragma once

#include <windows.h>

#include <cstdint>
#include <functional>
#include <optional>
#include <set>
#include <span>
#include <utility>

#include "client/video/letterbox.hpp"
#include "protocol/input_events.hpp"

namespace viewport::client {

class InputCapture {
public:
    struct Events {
        /// Input for the host, in order. Called on the window's thread.
        std::function<void(std::span<const protocol::InputEvent>)> send;
        /// Ctrl+Alt+Enter was pressed.
        std::function<void()> toggle_full_screen;
    };

    InputCapture(int picture_width, int picture_height);

    void set_events(Events events) { m_events = std::move(events); }

    /// True while the PC's sound plays on this laptop: the volume keys then stay here.
    void set_local_volume_keys(bool local) noexcept { m_local_volume_keys = local; }

    /// Where on the host's screen this point of the window's client area is; the nearest edge
    /// for a point beside the picture. std::nullopt while there is no picture.
    [[nodiscard]] std::optional<protocol::MouseMove> position_at(POINT client) const;

    /// The window's client area changed size (physical pixels).
    void set_window_size(UINT width, UINT height) noexcept;

    /// The stream's picture changed size; mouse positions map onto the new one.
    void set_picture_size(int picture_width, int picture_height) noexcept;

    /// false: the picture is never shown bigger than it is (matches the renderer's choice).
    void set_enlarge(bool enabled) noexcept;

    /// Handles an input message for `window`; std::nullopt for messages it does not own.
    [[nodiscard]] std::optional<LRESULT>
    handle(HWND window, UINT message, WPARAM wparam, LPARAM lparam);

    /// A key from the full-screen keyboard hook (see KeyboardHook); returns true to swallow it.
    /// While the stream window is in front, every key goes to the host this way, except
    /// Ctrl+Alt+Enter, which toggles full screen. Which events Windows still sees follows
    /// hook_key_rule.hpp, so no key is ever left held on this laptop when the hook goes away.
    [[nodiscard]] bool on_hook_key(const KBDLLHOOKSTRUCT& key, bool window_in_front);

    /// Sends a key to the host, keeping track of what is held.
    void forward_key(const protocol::KeyEvent& key);

    /// Releases every key and button held on the host and gives up mouse capture.
    void release_all();

private:
    [[nodiscard]] LRESULT on_key(UINT message, WPARAM wparam, LPARAM lparam);
    void on_mouse_move(POINT point);
    void on_button(HWND window, const protocol::MouseButtonEvent& button, POINT point);
    void send(const protocol::InputEvent& event);
    /// Whether the host has `scan_code` held down (either the left or the right key).
    [[nodiscard]] bool host_holds(std::uint8_t scan_code) const;

    Events m_events;
    float m_picture_width;
    float m_picture_height;
    UINT m_window_width = 0;
    UINT m_window_height = 0;
    bool m_enlarge = true;
    PictureRect m_picture{};
    std::optional<protocol::MouseMove> m_last_position;
    std::set<std::pair<std::uint8_t, bool>> m_keys_down; ///< (scan code, extended).
    std::set<protocol::MouseButton> m_buttons_down;
    bool m_swallow_enter_release = false; ///< Enter of Ctrl+Alt+Enter: its release stays local.
    bool m_local_volume_keys = false;
};

} // namespace viewport::client

// The window the host's screen is shown in.
//
// It hosts the video swap chain: the renderer draws the whole client area, so the window paints
// nothing itself (no background erase, which would flicker). Its keyboard and mouse input goes to
// the host through an InputCapture. Ctrl+Alt+Enter switches between the window and borderless
// full screen on its monitor. Closing it does not destroy it; the owner is told and ends the
// session, which destroys the window.

#pragma once

#include <windows.h>

#include <wil/resource.h>

#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#include "client/ui/input_capture.hpp"
#include "client/ui/keyboard_hook.hpp"
#include "client/ui/overlay_button.hpp"
#include "client/ui/status_banner.hpp"
#include "clipboard/drop_target.hpp"
#include "common/error.hpp"
#include "protocol/control_messages.hpp"
#include "protocol/input_events.hpp"
#include "ui/window.hpp"

namespace viewport::client {

class StreamWindow final : public ui::Window {
public:
    struct Events {
        /// The user closed the window. Must not destroy the StreamWindow synchronously.
        std::function<void()> close_requested;
        /// The client area changed size (physical pixels).
        std::function<void(UINT width, UINT height)> resized;
        /// Input for the host, in order.
        std::function<void(std::span<const protocol::InputEvent>)> input;
        /// The Ctrl+Alt+Del button was clicked.
        std::function<void()> secure_attention;
        /// The Lock button was clicked.
        std::function<void()> lock;
        /// Files or folders were dropped on the picture, at this point of the host's screen.
        std::function<void(std::vector<std::filesystem::path>, protocol::MouseMove)> dropped;
    };

    /// Creates the window hidden, sized so its client area fits the stream on the work area.
    [[nodiscard]] static Result<std::unique_ptr<StreamWindow>>
    create(std::string_view title, int stream_width, int stream_height);

    StreamWindow(const StreamWindow&) = delete;
    StreamWindow& operator=(const StreamWindow&) = delete;
    StreamWindow(StreamWindow&&) = delete;
    StreamWindow& operator=(StreamWindow&&) = delete;
    ~StreamWindow() override = default;

    /// Events are delivered on the window's thread from the next message on.
    void set_events(Events events);

    /// Shows and activates the window.
    void show();

    /// Shows the host's pointer shape over the picture (the arrow until the first one).
    void set_cursor(const protocol::CursorShape& shape);
    /// Hides or shows the pointer over the picture, as the host does.
    void set_cursor_visible(bool visible);

    void toggle_full_screen();
    [[nodiscard]] bool full_screen() const noexcept { return m_full_screen; }

    /// The stream's picture changed size (a resumed session with a different stream).
    void set_stream_size(int stream_width, int stream_height) noexcept;

    /// false: the picture is never shown bigger than it is (mouse aiming follows).
    void set_enlarge(bool enabled) noexcept { m_input.set_enlarge(enabled); }

    /// True while the PC's sound plays here: the volume keys then change this laptop's volume.
    void set_local_volume_keys(bool local) noexcept { m_input.set_local_volume_keys(local); }

    /// Forgets every key and button held for the host (the session feeding it is gone).
    void release_input() { m_input.release_all(); }

    /// Shows the "reconnecting" banner counting down to `deadline`, or hides it.
    void show_reconnecting(std::chrono::steady_clock::time_point deadline);
    void hide_reconnecting();

    /// Shows `message` (UTF-8) in the banner over the picture, e.g. why there is no video.
    /// Replaced by the countdown if the connection is lost; hidden with hide_reconnecting().
    void show_message(std::string_view message);

protected:
    std::optional<LRESULT> on_message(UINT message, WPARAM wparam, LPARAM lparam) override;

private:
    StreamWindow(int stream_width, int stream_height);

    /// Centres the window on its monitor's work area, as large as fits at the stream's size.
    void fit_to_work_area(int stream_width, int stream_height) const;
    /// The cursor to show over the client area right now (nullptr: hidden).
    [[nodiscard]] HCURSOR current_cursor() const noexcept;
    /// Applies a changed cursor at once if the pointer is over the client area.
    void refresh_cursor() const noexcept;
    /// Turns m_cursor_shape into m_cursor at this window's scaling.
    void apply_cursor_shape();
    /// Adds one of the buttons over the picture; a click lets go of everything held here first,
    /// so that nothing of it reaches the sign-in screen, and then runs `event`.
    void add_button(OverlayButton::Look look, std::function<void()> Events::* event);
    void on_dropped(std::vector<std::filesystem::path> files, POINT screen);
    /// Keeps the banner and the buttons in place over the picture.
    void move_overlays();

    Events m_events;
    clipboard::DropRegistration m_drop_target;
    InputCapture m_input;
    std::unique_ptr<StatusBanner> m_banner; ///< May be empty if it could not be created.
    std::vector<std::unique_ptr<OverlayButton>> m_buttons; ///< Likewise.
    std::unique_ptr<KeyboardHook> m_hook;                  ///< Installed only while full screen.
    bool m_full_screen = false;
    wil::unique_hcursor m_cursor; ///< The host's pointer shape; empty until it arrives.
    std::optional<protocol::CursorShape> m_cursor_shape; ///< As sent, redrawn on DPI changes.
    bool m_cursor_visible = true;
    WINDOWPLACEMENT m_windowed_placement{}; ///< Where to return from full screen.
};

} // namespace viewport::client

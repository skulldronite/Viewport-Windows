// The window the host's screen is shown in.
//
// It only hosts the video swap chain: the renderer draws the whole client area, so the window
// paints nothing itself (no background erase, which would flicker). Closing it does not destroy
// it; the owner is told and ends the session, which destroys the window.

#pragma once

#include <windows.h>

#include <functional>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>

#include "common/error.hpp"
#include "ui/window.hpp"

namespace viewport::client {

class StreamWindow final : public ui::Window {
public:
    struct Events {
        /// The user closed the window. Must not destroy the StreamWindow synchronously.
        std::function<void()> close_requested;
        /// The client area changed size (physical pixels).
        std::function<void(UINT width, UINT height)> resized;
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
    void set_events(Events events) { m_events = std::move(events); }

    /// Shows and activates the window.
    void show() const noexcept;

protected:
    std::optional<LRESULT> on_message(UINT message, WPARAM wparam, LPARAM lparam) override;

private:
    StreamWindow() = default;

    /// Centres the window on its monitor's work area, as large as fits at the stream's size.
    void fit_to_work_area(int stream_width, int stream_height) const;

    Events m_events;
};

} // namespace viewport::client

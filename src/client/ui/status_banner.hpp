// A strip near the top of the stream window, showing either a countdown ("Connection lost -
// reconnecting (29:41 left)") or a message from the host ("Video could not start: ...").
//
// It is a pop-up owned by the stream window, so it stays above it (in full screen too) without
// being part of its swap chain. It never takes the keyboard focus, and clicks on it fall through
// to the stream window. The countdown updates itself once a second; a message is word-wrapped
// and the strip grows to fit it.

#pragma once

#include <windows.h>

#include <wil/resource.h>

#include <chrono>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "common/error.hpp"
#include "ui/window.hpp"

namespace viewport::client {

class StatusBanner final : public ui::Window {
public:
    using Clock = std::chrono::steady_clock;

    /// Creates the banner hidden, owned by `owner`.
    [[nodiscard]] static Result<std::unique_ptr<StatusBanner>> create(HWND owner);

    StatusBanner(const StatusBanner&) = delete;
    StatusBanner& operator=(const StatusBanner&) = delete;
    StatusBanner(StatusBanner&&) = delete;
    StatusBanner& operator=(StatusBanner&&) = delete;
    ~StatusBanner() override = default;

    /// Shows the banner counting down to `deadline`.
    void show_until(Clock::time_point deadline);
    /// Shows `message` (UTF-8) until hidden or replaced.
    void show_message(std::string_view message);
    void hide();

    /// Moves the banner to the top centre of the owner's client area and sizes it to its text
    /// (after the owner moved or resized, or the text changed).
    void follow_owner();

protected:
    std::optional<LRESULT> on_message(UINT message, WPARAM wparam, LPARAM lparam) override;

private:
    explicit StatusBanner(HWND owner) noexcept : m_owner{owner} {}

    [[nodiscard]] std::wstring current_text() const;
    void paint();

    HWND m_owner;
    std::optional<Clock::time_point> m_deadline; ///< Set while counting down.
    std::wstring m_message;                      ///< Set while showing a message.
    wil::unique_hfont m_font;
};

} // namespace viewport::client

// A small strip near the top of the stream window: "Connection lost - reconnecting (29:41 left)".
//
// It is a pop-up owned by the stream window, so it stays above it (in full screen too) without
// being part of its swap chain. It never takes the keyboard focus, and clicks on it fall through
// to the stream window. The countdown updates itself once a second.

#pragma once

#include <windows.h>

#include <wil/resource.h>

#include <chrono>
#include <memory>
#include <optional>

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
    void hide();

    /// Moves the banner to the top centre of the owner's client area (after it moved or resized).
    void follow_owner();

protected:
    std::optional<LRESULT> on_message(UINT message, WPARAM wparam, LPARAM lparam) override;

private:
    explicit StatusBanner(HWND owner) noexcept : m_owner{owner} {}

    void paint();

    HWND m_owner;
    std::optional<Clock::time_point> m_deadline; ///< Set while shown.
    wil::unique_hfont m_font;
};

} // namespace viewport::client

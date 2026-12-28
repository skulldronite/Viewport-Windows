// A small button over the top of the stream window: "Ctrl+Alt+Del", "Lock".
//
// Buttons, not shortcuts: Windows keeps the real Ctrl+Alt+Del and Win+L for the laptop itself.
// Like the status banner each is a pop-up owned by the stream window, so it shows in full screen
// too; it never takes the keyboard focus.

#pragma once

#include <windows.h>

#include <wil/resource.h>

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "common/error.hpp"
#include "ui/window.hpp"

namespace viewport::client {

class OverlayButton final : public ui::Window {
public:
    struct Look {
        std::wstring label;
        int width_dips = 0;
        /// Where its left edge is, from the middle of the owner's client area.
        int left_dips = 0;
    };

    /// Creates the button hidden, owned by `owner`; `clicked` runs on the window's thread.
    [[nodiscard]] static Result<std::unique_ptr<OverlayButton>>
    create(HWND owner, Look look, std::function<void()> clicked);

    OverlayButton(const OverlayButton&) = delete;
    OverlayButton& operator=(const OverlayButton&) = delete;
    OverlayButton(OverlayButton&&) = delete;
    OverlayButton& operator=(OverlayButton&&) = delete;
    ~OverlayButton() override = default;

    void show();
    /// Moves the button to its place at the top of the owner's client area.
    void follow_owner();

protected:
    std::optional<LRESULT> on_message(UINT message, WPARAM wparam, LPARAM lparam) override;

private:
    OverlayButton(HWND owner, Look look, std::function<void()> clicked) noexcept
        : m_owner{owner}, m_look{std::move(look)}, m_clicked{std::move(clicked)} {}

    void paint();

    HWND m_owner;
    Look m_look;
    std::function<void()> m_clicked;
    wil::unique_hfont m_font;
};

} // namespace viewport::client

// The small "Ctrl+Alt+Del" button at the top of the stream window.
//
// A button, not a shortcut: Windows keeps the real Ctrl+Alt+Del for the laptop itself. Like the
// status banner it is a pop-up owned by the stream window, so it shows in full screen too; it
// never takes the keyboard focus.

#pragma once

#include <windows.h>

#include <wil/resource.h>

#include <functional>
#include <memory>
#include <optional>
#include <utility>

#include "common/error.hpp"
#include "ui/window.hpp"

namespace viewport::client {

class AttentionButton final : public ui::Window {
public:
    /// Creates the button hidden, owned by `owner`; `clicked` runs on the window's thread.
    [[nodiscard]] static Result<std::unique_ptr<AttentionButton>>
    create(HWND owner, std::function<void()> clicked);

    AttentionButton(const AttentionButton&) = delete;
    AttentionButton& operator=(const AttentionButton&) = delete;
    AttentionButton(AttentionButton&&) = delete;
    AttentionButton& operator=(AttentionButton&&) = delete;
    ~AttentionButton() override = default;

    void show();
    /// Moves the button to the top centre of the owner's client area.
    void follow_owner();

protected:
    std::optional<LRESULT> on_message(UINT message, WPARAM wparam, LPARAM lparam) override;

private:
    AttentionButton(HWND owner, std::function<void()> clicked) noexcept
        : m_owner{owner}, m_clicked{std::move(clicked)} {}

    void paint();

    HWND m_owner;
    std::function<void()> m_clicked;
    wil::unique_hfont m_font;
};

} // namespace viewport::client

// A scrollable window with the third-party license texts.

#pragma once

#include <windows.h>

#include <wil/resource.h>

#include <optional>

#include "ui/window.hpp"

namespace viewport::about {

class LicensesWindow final : public ui::Window {
public:
    /// Shows it over `owner`, which takes no input until it is closed.
    static void show(HWND owner);

protected:
    std::optional<LRESULT> on_message(UINT message, WPARAM wparam, LPARAM lparam) override;
    void on_scale_changed() override { lay_out(); }

private:
    [[nodiscard]] bool create(HWND owner);
    void lay_out();
    /// The text box's scroll bar in the current theme.
    void theme_scroll_bar() const noexcept;

    HWND m_text = nullptr;
    wil::unique_hfont m_font;
};

} // namespace viewport::about

// The About window: version, the video this PC can decode and encode, copyright and license,
// and a button for the third-party licenses.

#pragma once

#include <windows.h>

#include <wil/resource.h>

#include <array>
#include <optional>

#include "ui/window.hpp"

namespace viewport::about {

class AboutWindow final : public ui::Window {
public:
    /// Shows it over `owner`, which takes no input until it is closed.
    static void show(HWND owner);

protected:
    std::optional<LRESULT> on_message(UINT message, WPARAM wparam, LPARAM lparam) override;
    void on_scale_changed() override { lay_out(); }

private:
    [[nodiscard]] bool create(HWND owner);
    void create_controls();
    void lay_out();

    HWND m_title = nullptr;
    HWND m_video = nullptr;
    HWND m_legal = nullptr;
    HWND m_licenses = nullptr;
    HWND m_close = nullptr;
    wil::unique_hfont m_title_font;
    wil::unique_hfont m_body_font;
};

} // namespace viewport::about

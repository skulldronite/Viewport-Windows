#include "about/licenses_window.hpp"

#include <windows.h>

#include <uxtheme.h>

#include <optional>

#include "about/license_text.hpp"
#include "common/log.hpp"
#include "ui/controls.hpp"
#include "ui/modal.hpp"
#include "ui/theme.hpp"

namespace viewport::about {

namespace {

// Sizes in device-independent pixels; the font in points.
constexpr int k_width = 640;
constexpr int k_height = 480;
constexpr int k_margin = 8;
constexpr int k_points = 9;

} // namespace

void LicensesWindow::show(HWND owner) {
    LicensesWindow window;
    if (window.create(owner)) {
        ui::run_modal(owner, window.handle());
    }
}

bool LicensesWindow::create(HWND owner) {
    const Status created = create_window({
        .class_name = L"Viewport.LicensesWindow",
        .title = L"Third-party licenses",
        .style = WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
        .width_dips = k_width,
        .height_dips = k_height,
        .owner = owner,
        .keeps_size = true,
    });
    if (!created) {
        log::warning("no Licenses window: {}", created.error().describe());
        return false;
    }
    m_text = ui::create_control(
        handle(),
        L"EDIT",
        "",
        ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | WS_VSCROLL | WS_TABSTOP,
        0
    );
    ui::set_text(m_text, license_text());
    lay_out();
    ui::theme::attach(handle());
    theme_scroll_bar();
    ui::center_over(handle(), owner);
    SetFocus(m_text);
    return true;
}

void LicensesWindow::lay_out() {
    if (m_text == nullptr) {
        return;
    }
    m_font = ui::create_font(dpi(), k_points);
    ui::set_font(m_text, m_font.get());
    RECT area{};
    GetClientRect(handle(), &area);
    const int margin = scale(k_margin);
    ui::move(m_text, margin, margin, area.right - (2 * margin), area.bottom - (2 * margin));
}

void LicensesWindow::theme_scroll_bar() const noexcept {
    // The dark scroll bar Explorer's own windows use; light has the ordinary one.
    SetWindowTheme(m_text, ui::theme::dark() ? L"DarkMode_Explorer" : nullptr, nullptr);
}

std::optional<LRESULT> LicensesWindow::on_message(UINT message, WPARAM wparam, LPARAM lparam) {
    if (const auto themed = ui::theme::on_message(handle(), message, wparam, lparam)) {
        return themed;
    }
    switch (message) {
        case WM_SETTINGCHANGE:
        case WM_SYSCOLORCHANGE:
            theme_scroll_bar(); // theme::on_message has followed the change
            return std::nullopt;
        case WM_SIZE:
            lay_out();
            return 0;
        case WM_COMMAND:
            if (LOWORD(wparam) == IDCANCEL) { // the Escape key
                SendMessageW(handle(), WM_CLOSE, 0, 0);
                return 0;
            }
            return std::nullopt;
        case WM_CLOSE:
            ui::close_modal(handle());
            return 0;
        default:
            return std::nullopt;
    }
}

} // namespace viewport::about

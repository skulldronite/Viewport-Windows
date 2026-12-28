#include "about/about_window.hpp"

#include <windows.h>

#include <format>
#include <optional>
#include <string>

#include "about/capabilities.hpp"
#include "about/licenses_window.hpp"
#include "common/log.hpp"
#include "common/version.hpp"
#include "ui/controls.hpp"
#include "ui/modal.hpp"
#include "ui/theme.hpp"

namespace viewport::about {

namespace {

constexpr int k_licenses_id = 101;

// Sizes in device-independent pixels; fonts in points.
constexpr int k_width = 380;
constexpr int k_height = 290;
constexpr int k_title_points = 13;
constexpr int k_body_points = 10;

constexpr int k_left = 24;
constexpr int k_title_top = 20;
constexpr int k_title_height = 28;
constexpr int k_video_top = 64;
constexpr int k_legal_top = 146;
constexpr int k_text_height = 66;
constexpr int k_buttons_top = 232;
constexpr int k_button_width = 128;
constexpr int k_button_height = 34;

} // namespace

void AboutWindow::show(HWND owner) {
    AboutWindow window;
    if (window.create(owner)) {
        ui::run_modal(owner, window.handle());
    }
}

bool AboutWindow::create(HWND owner) {
    const Status created = create_window({
        .class_name = L"Viewport.AboutWindow",
        .title = L"About Viewport",
        .style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN,
        .width_dips = k_width,
        .height_dips = k_height,
        .owner = owner,
        .keeps_size = true,
    });
    if (!created) {
        log::warning("no About window: {}", created.error().describe());
        return false;
    }
    create_controls();
    lay_out();
    ui::theme::attach(handle());
    ui::center_over(handle(), owner);
    return true;
}

void AboutWindow::create_controls() {
    auto* const parent = handle();
    const Capabilities found = probe_capabilities();
    m_title =
        ui::create_control(parent, L"STATIC", std::format("Viewport {}", k_version), SS_LEFT, 0);
    m_video = ui::create_control(
        parent,
        L"STATIC",
        std::format(
            "Video this PC can handle\r\nDecode: {}\r\nEncode: {}",
            describe(found.decode),
            describe(found.encode)
        ),
        SS_LEFT,
        0
    );
    m_legal = ui::create_control(
        parent,
        L"STATIC",
        "Copyright (c) 2026 Vishan Karunaratne\r\njellyfishes16@gmail.com\r\n"
        "BSD 3-Clause License",
        SS_LEFT | SS_NOPREFIX,
        0
    );
    m_licenses = ui::create_control(
        parent, L"BUTTON", "Licenses", BS_PUSHBUTTON | WS_TABSTOP, k_licenses_id
    );
    m_close =
        ui::create_control(parent, L"BUTTON", "Close", BS_DEFPUSHBUTTON | WS_TABSTOP, IDCANCEL);
    SetFocus(m_close);
}

void AboutWindow::lay_out() {
    m_title_font = ui::create_font(dpi(), k_title_points, true);
    m_body_font = ui::create_font(dpi(), k_body_points);
    ui::set_font(m_title, m_title_font.get());
    for (HWND control : {m_video, m_legal, m_licenses, m_close}) {
        ui::set_font(control, m_body_font.get());
    }
    const int left = scale(k_left);
    const int wide = scale(k_width - (2 * k_left));
    const int button = scale(k_button_width);
    const int tall = scale(k_button_height);
    ui::move(m_title, left, scale(k_title_top), wide, scale(k_title_height));
    ui::move(m_video, left, scale(k_video_top), wide, scale(k_text_height));
    ui::move(m_legal, left, scale(k_legal_top), wide, scale(k_text_height));
    ui::move(m_licenses, left, scale(k_buttons_top), button, tall);
    ui::move(m_close, left + wide - button, scale(k_buttons_top), button, tall);
}
std::optional<LRESULT> AboutWindow::on_message(UINT message, WPARAM wparam, LPARAM lparam) {
    if (const auto themed = ui::theme::on_message(handle(), message, wparam, lparam)) {
        return themed;
    }
    switch (message) {
        case WM_COMMAND:
            if (LOWORD(wparam) == k_licenses_id) {
                LicensesWindow::show(handle());
                return 0;
            }
            if (LOWORD(wparam) == IDCANCEL) { // Close, and the Escape key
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

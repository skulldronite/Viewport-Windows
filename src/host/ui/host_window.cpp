#include "host/ui/host_window.hpp"

#include <windows.h>

#include <format>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "about/about_window.hpp"
#include "common/error.hpp"
#include "common/version.hpp"
#include "crypto/pin.hpp"
#include "net/endpoint.hpp"
#include "ui/controls.hpp"
#include "ui/info_button.hpp"
#include "ui/theme.hpp"
#include "ui/window.hpp"

namespace viewport::host {

namespace {

constexpr UINT k_refresh_message = WM_APP + 1;
constexpr int k_new_pin_id = 101;
constexpr int k_disconnect_id = 102;
constexpr int k_about_id = 103;
constexpr int k_send_id = 104;

// Layout in device-independent pixels (100% scaling).
constexpr int k_width = 460;
constexpr int k_height = 400;
constexpr int k_margin = 24;
constexpr int k_button_width = 128;
constexpr int k_button_height = 34;
constexpr int k_button_gap = 12;

// Font sizes in points.
constexpr int k_headline_points = 13;
constexpr int k_body_points = 10;
constexpr int k_pin_points = 36;
constexpr int k_small_points = 9;

/// "482915" -> "482 915", easier to read across a room.
[[nodiscard]] std::string spaced_pin(const crypto::Pin& pin) {
    const auto digits = pin.digits();
    return std::format("{} {}", digits.substr(0, 3), digits.substr(3));
}

[[nodiscard]] std::string format_addresses(const std::vector<net::LocalAddress>& addresses) {
    if (addresses.empty()) {
        return "No network connection found.";
    }
    std::string text;
    for (const auto& local : addresses) {
        if (!text.empty()) {
            text += "\r\n";
        }
        text += std::format("{}    ({})", net::to_string(local.address), local.adapter_name);
    }
    return text;
}

} // namespace

HostWindow::HostWindow(Actions actions, std::string addresses)
    : m_actions{std::move(actions)}, m_addresses{std::move(addresses)} {}

Result<std::unique_ptr<HostWindow>>
HostWindow::create(Actions actions, const std::vector<net::LocalAddress>& addresses) {
    // Private constructor, so std::make_unique cannot be used.
    std::unique_ptr<HostWindow> window{
        new HostWindow{std::move(actions), format_addresses(addresses)}
    };
    const std::wstring title = std::wstring{L"Viewport Host "} + std::wstring{k_version_wide};
    const Creation creation{
        .class_name = L"Viewport.HostWindow",
        .title = title,
        .style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN,
        .ex_style = 0,
        .width_dips = k_width,
        .height_dips = k_height,
        .resizable = true,
    };
    if (auto created = window->create_window(creation); !created) {
        return std::unexpected{std::move(created.error())};
    }
    return window;
}

void HostWindow::show(int show_command) const noexcept {
    ShowWindow(handle(), show_command);
    UpdateWindow(handle());
}

void HostWindow::show_pin(const crypto::Pin& pin) {
    update_status([&pin](Status& status) { status.pin = spaced_pin(pin); });
}

void HostWindow::show_connected(const net::Endpoint& client) {
    update_status([&client](Status& status) {
        status.connected = true;
        status.present = true;
        status.headline = std::format("Connected to {}", net::to_string(client.address));
        status.event.clear();
    });
}

void HostWindow::show_disconnected(const std::string& reason) {
    update_status([&reason](Status& status) {
        status.connected = false;
        status.present = false;
        status.headline = "Waiting for the other PC to connect";
        status.event = reason;
    });
}

void HostWindow::show_waiting(const net::Endpoint& client) {
    update_status([&client](Status& status) {
        status.connected = true; // "Disconnect" stops the waiting
        status.present = false;
        status.headline =
            std::format("Waiting for {} to reconnect", net::to_string(client.address));
        status.event = "The connection was lost. The other PC can come back within 30 minutes.";
    });
}

void HostWindow::show_event(const std::string& event) {
    update_status([&event](Status& status) { status.event = event; });
}

template <typename Update>
void HostWindow::update_status(Update update) {
    {
        const std::scoped_lock lock{m_status_mutex};
        update(m_status);
    }
    request_refresh();
}

void HostWindow::request_refresh() const noexcept {
    if (HWND target = m_post_target.load(std::memory_order_acquire); target != nullptr) {
        PostMessageW(target, k_refresh_message, 0, 0);
    }
}

std::optional<LRESULT> HostWindow::on_message(UINT message, WPARAM wparam, LPARAM lparam) {
    if (const auto themed = ui::theme::on_message(handle(), message, wparam, lparam)) {
        return themed;
    }
    switch (message) {
        case WM_CREATE:
            m_post_target.store(handle(), std::memory_order_release);
            create_controls();
            apply_fonts();
            layout();
            ui::theme::set_muted(m_event);
            ui::theme::attach(handle());
            refresh();
            return 0;
        case WM_SIZE:
            layout();
            return 0;
        case k_refresh_message:
            refresh();
            return 0;
        case WM_COMMAND:
            if (HIWORD(wparam) == BN_CLICKED) {
                const int id = LOWORD(wparam);
                if (id == k_new_pin_id && m_actions.new_pin) {
                    m_actions.new_pin();
                } else if (id == k_disconnect_id && m_actions.disconnect) {
                    m_actions.disconnect();
                } else if (id == k_send_id && m_actions.send_to) {
                    m_actions.send_to();
                } else if (id == k_about_id) {
                    about::AboutWindow::show(handle());
                }
                return 0;
            }
            return std::nullopt;
        case WM_CLOSE:
            close();
            return 0;
        case WM_DESTROY:
            m_post_target.store(nullptr, std::memory_order_release);
            PostQuitMessage(0);
            return 0;
        default:
            return std::nullopt;
    }
}

void HostWindow::close() {
    if (m_asking) {
        return; // the question is open already
    }
    m_asking = true;
    const bool agreed = !m_actions.may_close || m_actions.may_close();
    m_asking = false;
    if (agreed) {
        DestroyWindow(handle());
    }
}

void HostWindow::create_controls() {
    auto* const parent = handle();
    m_headline = ui::create_control(parent, L"STATIC", "", SS_LEFT | SS_NOPREFIX, 0);
    m_pin_label = ui::create_control(parent, L"STATIC", "PIN", SS_LEFT, 0);
    m_pin = ui::create_control(parent, L"STATIC", "", SS_LEFT | SS_NOPREFIX, 0);
    m_address_label =
        ui::create_control(parent, L"STATIC", "On the other PC, connect to:", SS_LEFT, 0);
    m_address_list = ui::create_control(parent, L"STATIC", m_addresses, SS_LEFT | SS_NOPREFIX, 0);
    m_new_pin_button =
        ui::create_control(parent, L"BUTTON", "New PIN", BS_PUSHBUTTON | WS_TABSTOP, k_new_pin_id);
    m_disconnect_button = ui::create_control(
        parent, L"BUTTON", "Disconnect", BS_PUSHBUTTON | WS_TABSTOP, k_disconnect_id
    );
    m_send_button =
        ui::create_control(parent, L"BUTTON", "Send To PC", BS_PUSHBUTTON | WS_TABSTOP, k_send_id);
    m_event = ui::create_control(parent, L"STATIC", "", SS_LEFT | SS_NOPREFIX, 0); // wraps
    m_about = ui::create_info_button(parent, k_about_id);
}

void HostWindow::on_scale_changed() {
    apply_fonts();
    layout();
}

void HostWindow::apply_fonts() {
    const UINT current = dpi();
    m_headline_font = ui::create_font(current, k_headline_points, true);
    m_body_font = ui::create_font(current, k_body_points);
    m_pin_font = ui::create_font(current, k_pin_points, true);
    m_small_font = ui::create_font(current, k_small_points);

    ui::set_font(m_headline, m_headline_font.get());
    ui::set_font(m_pin_label, m_body_font.get());
    ui::set_font(m_pin, m_pin_font.get());
    ui::set_font(m_address_label, m_body_font.get());
    ui::set_font(m_address_list, m_body_font.get());
    ui::set_font(m_new_pin_button, m_body_font.get());
    ui::set_font(m_disconnect_button, m_body_font.get());
    ui::set_font(m_send_button, m_body_font.get());
    ui::set_font(m_event, m_small_font.get());
}

// The positions below are layout coordinates in DIPs, top to bottom; naming each would add
// noise without meaning. Text takes the window's width, the message below the buttons the
// height that is left.
// NOLINTBEGIN(readability-magic-numbers)
void HostWindow::layout() const {
    RECT area{};
    GetClientRect(handle(), &area);
    const int left = scale(k_margin);
    const int width = area.right - (2 * left);
    ui::move(m_headline, left, scale(20), width - scale(36), scale(28));
    ui::move(m_about, left + width - scale(28), scale(20), scale(28), scale(28));
    ui::move(m_pin_label, left, scale(66), width, scale(20));
    ui::move(m_pin, left, scale(86), width, scale(62));
    ui::move(m_address_label, left, scale(160), width, scale(20));
    ui::move(m_address_list, left, scale(182), width, scale(64));
    ui::move(m_new_pin_button, left, scale(258), scale(k_button_width), scale(k_button_height));
    ui::move(
        m_disconnect_button,
        left + scale(k_button_width + k_button_gap),
        scale(258),
        scale(k_button_width),
        scale(k_button_height)
    );
    ui::move(
        m_send_button,
        left + scale(2 * (k_button_width + k_button_gap)),
        scale(258),
        scale(k_button_width),
        scale(k_button_height)
    );
    ui::move(m_event, left, scale(306), width, area.bottom - scale(306 + 18)); // wraps
    // A label repaints only what is newly uncovered, which leaves text wrapped the old way.
    RedrawWindow(handle(), nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
}
// NOLINTEND(readability-magic-numbers)
void HostWindow::refresh() {
    Status status;
    {
        const std::scoped_lock lock{m_status_mutex};
        status = m_status;
    }
    ui::set_text(m_headline, status.headline);
    ui::set_text(m_pin, status.pin);
    ui::set_text(m_event, status.event);
    EnableWindow(m_disconnect_button, status.connected ? TRUE : FALSE);
    EnableWindow(m_send_button, status.present ? TRUE : FALSE);
}

} // namespace viewport::host

#include "client/ui/connect_window.hpp"

#include <windows.h>

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "about/about_window.hpp"
#include "client/session_controller.hpp"
#include "client/settings.hpp"
#include "client/video/video_device.hpp"
#include "common/error.hpp"
#include "common/version.hpp"
#include "crypto/pin.hpp"
#include "net/endpoint.hpp"
#include "protocol/constants.hpp"
#include "ui/controls.hpp"
#include "ui/info_button.hpp"
#include "ui/theme.hpp"
#include "ui/window.hpp"

namespace viewport::client {

namespace {

constexpr UINT k_wake = WM_APP + 1;
constexpr UINT k_settled = WM_APP + 2; // the controls have their sizes and theme
constexpr int k_connect_id = 101;
constexpr int k_address_id = 108;
constexpr int k_remove_id = 109;
constexpr int k_about_id = 110;
constexpr int k_first_box_id = 200;

// Layout in device-independent pixels (100% scaling).
constexpr int k_width = 560; // room for a computer's name and address
constexpr int k_height = 678;
constexpr int k_field_left = 164;
constexpr int k_title_points = 13;
constexpr int k_body_points = 10;

} // namespace

ConnectWindow::ConnectWindow() : m_settings{load_settings()} {}

Result<std::unique_ptr<ConnectWindow>> ConnectWindow::create() {
    // Private constructor, so std::make_unique cannot be used.
    std::unique_ptr<ConnectWindow> window{new ConnectWindow{}};
    const std::wstring title = std::wstring{L"Viewport "} + std::wstring{k_version_wide};
    const Creation creation{
        .class_name = L"Viewport.ConnectWindow",
        .title = title,
        .style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
        .ex_style = 0,
        .width_dips = k_width,
        .height_dips = k_height,
        .keeps_size = true,
    };
    if (auto created = window->create_window(creation); !created) {
        return std::unexpected{std::move(created.error())};
    }
    return window;
}

ConnectWindow::~ConnectWindow() {
    // The session and its threads stop while everything they report into is alive.
    m_controller.reset();
}

void ConnectWindow::show(int show_command) const noexcept {
    ShowWindow(handle(), show_command);
    UpdateWindow(handle());
}

std::optional<LRESULT> ConnectWindow::on_message(UINT message, WPARAM wparam, LPARAM lparam) {
    if (const auto themed = ui::theme::on_message(handle(), message, wparam, lparam)) {
        return themed;
    }
    switch (message) {
        case WM_CREATE:
            m_post_target.store(handle(), std::memory_order_release);
            m_controller = std::make_unique<SessionController>(
                SessionController::View{
                    .stage_changed = [this](SessionController::Stage stage) { show_stage(stage); },
                    .show_status = [this](const std::string& text) { set_status(text); },
                    .pc_connected =
                        [this](const SavedPc& pc) {
                            remember_pc(m_settings.pcs, pc);
                            save_settings(m_settings);
                            m_address.show(m_settings.pcs);
                        },
                    .show_connect_window =
                        [this](bool visible) {
                            ShowWindow(handle(), visible ? SW_SHOW : SW_HIDE);
                            if (visible) {
                                SetForegroundWindow(handle());
                            }
                        },
                },
                [this] { wake(); }
            );
            apply_settings();
            create_controls();
            apply_fonts();
            layout();
            ui::order_tabs_by_position(handle());
            ui::theme::attach(handle());
            show_stage(SessionController::Stage::Idle);
            PostMessageW(handle(), k_settled, 0, 0);
            set_status("Enter the address and PIN shown on your PC.");
            if (m_settings.pcs.empty()) {
                m_address.focus();
            } else {
                SetFocus(m_pin); // the last PC is already filled in
            }
            return 0;
        case WM_COMMAND:
            if (m_address.on_command(LOWORD(wparam), HIWORD(wparam), m_settings.pcs)) {
                save_settings(m_settings);
                return 0;
            }
            if (m_boxes.on_clipboard_chosen(LOWORD(wparam), HIWORD(wparam), m_settings)) {
                save_settings(m_settings);
                apply_settings();
                m_boxes.enable(true, m_settings.clipboard); // chosen only when idle
                return 0;
            }
            if (HIWORD(wparam) != BN_CLICKED) {
                return std::nullopt;
            }
            if (LOWORD(wparam) == k_about_id) {
                about::AboutWindow::show(handle());
                return 0;
            }
            if (LOWORD(wparam) == k_connect_id) {
                on_connect_clicked();
                return 0;
            }
            if (m_boxes.on_clicked(LOWORD(wparam), m_settings)) {
                save_settings(m_settings);
                apply_settings();
                return 0;
            }
            return std::nullopt;
        case WM_HSCROLL:
            m_quality.on_scroll();
            return 0;
        case k_settled: // sizing and theming have made the drop-down select its text
            m_address.show_from_start();
            return 0;
        case k_wake:
            if (m_controller) {
                m_controller->on_wake();
            }
            return 0;
        case WM_DESTROY:
            m_post_target.store(nullptr, std::memory_order_release);
            m_controller.reset();
            PostQuitMessage(0);
            return 0;
        default:
            return std::nullopt;
    }
}

void ConnectWindow::create_controls() {
    auto* const parent = handle();
    m_title = ui::create_control(parent, L"STATIC", "Connect to your PC", SS_LEFT, 0);
    m_about = ui::create_info_button(parent, k_about_id);
    m_address.create(parent, k_address_id, k_remove_id);
    m_address.show(m_settings.pcs);
    m_pin_label = ui::create_control(parent, L"STATIC", "PIN", SS_LEFT, 0);
    m_pin = ui::create_control(
        parent,
        L"EDIT",
        "",
        ES_AUTOHSCROLL | ES_NUMBER | WS_TABSTOP | WS_BORDER,
        0,
        WS_EX_CLIENTEDGE
    );
    const auto device = create_video_device();
    auto heading = m_headings.begin();
    for (const char* text : {"Picture", "Video", "Sound and sharing"}) {
        *heading++ = ui::create_control(parent, L"STATIC", text, SS_LEFT, 0);
    }
    m_quality.create(parent, m_settings.quality, device && device->decoders.hevc_main);
    m_boxes.create(parent, k_first_box_id, m_settings);
    m_connect = ui::create_control(
        parent, L"BUTTON", "Connect", BS_DEFPUSHBUTTON | WS_TABSTOP, k_connect_id
    );
    m_status = ui::create_control(parent, L"STATIC", "", SS_LEFT | SS_NOPREFIX, 0);

    SendMessageW(m_pin, EM_SETLIMITTEXT, crypto::k_pin_digits, 0);
}

void ConnectWindow::on_scale_changed() {
    apply_fonts();
    layout();
    PostMessageW(handle(), k_settled, 0, 0);
}

void ConnectWindow::apply_fonts() {
    m_title_font = ui::create_font(dpi(), k_title_points, true);
    m_body_font = ui::create_font(dpi(), k_body_points);
    ui::set_font(m_title, m_title_font.get());
    m_heading_font = ui::create_font(dpi(), k_body_points, true);
    for (HWND heading : m_headings) {
        ui::set_font(heading, m_heading_font.get());
    }
    for (HWND control : {
             m_pin_label,
             m_pin,
             m_connect,
             m_status,
             m_about,
         }) {
        ui::set_font(control, m_body_font.get());
    }
    m_address.set_font(m_body_font.get());
    m_quality.set_font(m_body_font.get());
    m_boxes.set_font(m_body_font.get());
}

// Layout coordinates in DIPs, top to bottom; naming each would add noise without meaning.
// NOLINTBEGIN(readability-magic-numbers)
void ConnectWindow::layout() const {
    const Columns columns{
        .label_left = scale(24),
        .field_left = scale(k_field_left),
        .field_width = scale(k_width - k_field_left - 24),
    };
    const int left = columns.label_left;
    const int wide = scale(k_width - 48);
    ui::move(m_title, left, scale(16), wide - scale(36), scale(28));
    ui::move(m_about, scale(k_width - 24 - 28), scale(16), scale(28), scale(28));
    m_address.layout(left, columns.field_left, columns.field_width, scale(58), dpi());
    ui::move(m_pin_label, left, scale(98), scale(100), scale(22));
    ui::move(m_pin, columns.field_left, scale(94), columns.field_width, scale(28));
    auto heading = m_headings.begin();
    for (const int top : {134, 274, 408}) {
        ui::move(*heading++, left, scale(top), wide, scale(20));
    }
    m_quality.layout(columns, scale(158), scale(298), dpi());
    m_boxes.layout(columns, scale(190), scale(432), dpi());
    ui::move(m_connect, columns.field_left, scale(592), scale(128), scale(34));
    ui::move(m_status, left, scale(634), wide, scale(40));
}
// NOLINTEND(readability-magic-numbers)
void ConnectWindow::on_connect_clicked() {
    const auto stage = m_controller->stage();
    if (stage == SessionController::Stage::Connected
        || stage == SessionController::Stage::Reconnecting) {
        m_controller->disconnect();
        return;
    }
    if (stage != SessionController::Stage::Idle) {
        return;
    }
    const auto address = net::parse_ipv4(m_address.address());
    if (!address) {
        set_status("That PC address is not valid. It looks like 192.168.1.20.");
        m_address.focus();
        return;
    }
    const auto pin = crypto::Pin::parse(ui::get_text(m_pin));
    if (!pin) {
        set_status("The PIN is the 6-digit number shown on your PC.");
        SetFocus(m_pin);
        return;
    }
    const StreamQuality ticked = m_settings.quality; // the checkboxes are not among the lists
    m_settings.quality = m_quality.selected();
    m_settings.quality.match_display = ticked.match_display;
    m_settings.quality.full_colour = ticked.full_colour;
    save_settings(m_settings);
    m_controller->set_quality(m_settings.quality);
    m_controller->connect(
        net::Endpoint{.address = *address, .port = protocol::k_default_port}, *pin
    );
}

void ConnectWindow::apply_settings() {
    m_controller->set_keep_awake(m_settings.keep_awake);
    m_controller->set_audio(m_settings.audio);
    m_controller->set_clipboard(m_settings.clipboard);
    m_controller->set_separate_tile_icon(m_settings.separate_tile_icon);
    m_controller->set_send_copies_at_once(m_settings.send_copies_at_once);
    m_controller->set_enlarge(!m_settings.never_enlarge); // applies to a running stream too
}
void ConnectWindow::show_stage(SessionController::Stage stage) {
    using Stage = SessionController::Stage;
    const bool idle = stage == Stage::Idle;
    const bool in_session = stage == Stage::Connected || stage == Stage::Reconnecting;
    m_address.enable(idle);
    EnableWindow(m_pin, idle ? TRUE : FALSE);
    m_quality.enable(idle);
    m_boxes.enable(idle, m_settings.clipboard);
    EnableWindow(m_connect, stage == Stage::Connecting ? FALSE : TRUE);
    ui::set_text(m_connect, in_session ? "Disconnect" : "Connect");
}

void ConnectWindow::set_status(const std::string& text) const {
    ui::set_text(m_status, text);
}

void ConnectWindow::wake() const noexcept {
    if (HWND target = m_post_target.load(std::memory_order_acquire); target != nullptr) {
        PostMessageW(target, k_wake, 0, 0);
    }
}

} // namespace viewport::client

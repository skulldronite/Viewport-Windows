#include "client/ui/connect_window.hpp"

#include <windows.h>

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "client/session_controller.hpp"
#include "client/settings.hpp"
#include "common/error.hpp"
#include "common/version.hpp"
#include "crypto/pin.hpp"
#include "net/endpoint.hpp"
#include "protocol/constants.hpp"
#include "ui/controls.hpp"
#include "ui/window.hpp"

namespace viewport::client {

namespace {

constexpr UINT k_wake = WM_APP + 1;
constexpr int k_connect_id = 101;
constexpr int k_keep_awake_id = 102;
constexpr int k_audio_id = 103;
constexpr int k_enlarge_id = 104;
constexpr int k_match_display_id = 105;
constexpr int k_full_colour_id = 106;
constexpr int k_clipboard_id = 107;
constexpr int k_max_address_length = 15; // "255.255.255.255"

// Layout in device-independent pixels (100% scaling).
constexpr int k_width = 420;
constexpr int k_height = 554;
constexpr int k_title_points = 13;
constexpr int k_body_points = 10;

void set_checked(HWND box, bool checked) noexcept {
    SendMessageW(box, BM_SETCHECK, checked ? BST_CHECKED : BST_UNCHECKED, 0);
}

[[nodiscard]] bool is_checked(HWND box) noexcept {
    return SendMessageW(box, BM_GETCHECK, 0, 0) == BST_CHECKED;
}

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
    switch (message) {
        case WM_CREATE:
            m_post_target.store(handle(), std::memory_order_release);
            m_controller = std::make_unique<SessionController>(
                SessionController::View{
                    .stage_changed = [this](SessionController::Stage stage) { show_stage(stage); },
                    .show_status = [this](const std::string& text) { set_status(text); },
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
            m_controller->set_keep_awake(m_settings.keep_awake);
            m_controller->set_audio(m_settings.audio);
            m_controller->set_clipboard(m_settings.clipboard);
            m_controller->set_enlarge(!m_settings.never_enlarge);
            create_controls();
            apply_fonts();
            layout();
            show_stage(SessionController::Stage::Idle);
            set_status("Enter the address and PIN shown on your PC.");
            SetFocus(m_address);
            return 0;
        case WM_DPICHANGED: {
            // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast,performance-no-int-to-ptr)
            const auto* suggested = reinterpret_cast<const RECT*>(lparam);
            SetWindowPos(
                handle(),
                nullptr,
                suggested->left,
                suggested->top,
                suggested->right - suggested->left,
                suggested->bottom - suggested->top,
                SWP_NOZORDER | SWP_NOACTIVATE
            );
            apply_fonts();
            layout();
            return 0;
        }
        case WM_CTLCOLORSTATIC: {
            // Labels sit on the window background. Disabled edit boxes send this message too;
            // they keep the default (greyed) look.
            // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast,performance-no-int-to-ptr)
            const auto* const control = reinterpret_cast<const HWND__*>(lparam);
            if (control == m_address || control == m_pin) {
                return std::nullopt;
            }
            // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast,performance-no-int-to-ptr)
            auto* const device = reinterpret_cast<HDC>(wparam);
            SetTextColor(device, GetSysColor(COLOR_WINDOWTEXT));
            SetBkColor(device, GetSysColor(COLOR_WINDOW));
            // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
            return reinterpret_cast<LRESULT>(GetSysColorBrush(COLOR_WINDOW));
        }
        case WM_COMMAND:
            if (HIWORD(wparam) == BN_CLICKED && on_clicked(LOWORD(wparam))) {
                return 0;
            }
            return std::nullopt;
        case WM_HSCROLL:
            m_quality.on_scroll();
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

bool ConnectWindow::on_clicked(int id) {
    switch (id) {
        case k_connect_id:
            on_connect_clicked();
            return true;
        case k_keep_awake_id:
            on_keep_awake_clicked();
            return true;
        case k_audio_id:
            on_audio_clicked();
            return true;
        case k_clipboard_id:
            on_clipboard_clicked();
            return true;
        case k_enlarge_id:
            on_enlarge_clicked();
            return true;
        case k_match_display_id:
            on_match_display_clicked();
            return true;
        case k_full_colour_id:
            on_full_colour_clicked();
            return true;
        default:
            return false;
    }
}

void ConnectWindow::create_controls() {
    auto* const parent = handle();
    m_title = ui::create_control(parent, L"STATIC", "Connect to your PC", SS_LEFT, 0);
    m_address_label = ui::create_control(parent, L"STATIC", "PC address", SS_LEFT, 0);
    m_address = ui::create_control(
        parent, L"EDIT", "", ES_AUTOHSCROLL | WS_TABSTOP | WS_BORDER, 0, WS_EX_CLIENTEDGE
    );
    m_pin_label = ui::create_control(parent, L"STATIC", "PIN", SS_LEFT, 0);
    m_pin = ui::create_control(
        parent,
        L"EDIT",
        "",
        ES_AUTOHSCROLL | ES_NUMBER | WS_TABSTOP | WS_BORDER,
        0,
        WS_EX_CLIENTEDGE
    );
    m_quality.create(parent, m_settings.quality);
    m_audio = ui::create_control(
        parent,
        L"BUTTON",
        "Play the PC's sound on this laptop",
        BS_AUTOCHECKBOX | WS_TABSTOP,
        k_audio_id
    );
    m_clipboard = ui::create_control(
        parent, L"BUTTON", "Share the clipboard", BS_AUTOCHECKBOX | WS_TABSTOP, k_clipboard_id
    );
    m_keep_awake = ui::create_control(
        parent,
        L"BUTTON",
        "Keep this laptop awake while streaming",
        BS_AUTOCHECKBOX | WS_TABSTOP,
        k_keep_awake_id
    );
    m_never_enlarge = ui::create_control(
        parent,
        L"BUTTON",
        "Never stretch a smaller PC screen",
        BS_AUTOCHECKBOX | WS_TABSTOP,
        k_enlarge_id
    );
    m_match_display = ui::create_control(
        parent,
        L"BUTTON",
        "Match the PC's screen to this one",
        BS_AUTOCHECKBOX | WS_TABSTOP,
        k_match_display_id
    );
    m_full_colour = ui::create_control(
        parent,
        L"BUTTON",
        "Full colour (sharper coloured text)",
        BS_AUTOCHECKBOX | WS_TABSTOP,
        k_full_colour_id
    );
    m_connect = ui::create_control(
        parent, L"BUTTON", "Connect", BS_DEFPUSHBUTTON | WS_TABSTOP, k_connect_id
    );
    m_status = ui::create_control(parent, L"STATIC", "", SS_LEFT | SS_NOPREFIX, 0);

    SendMessageW(m_address, EM_SETLIMITTEXT, k_max_address_length, 0);
    SendMessageW(m_pin, EM_SETLIMITTEXT, crypto::k_pin_digits, 0);
    set_checked(m_audio, m_settings.audio);
    set_checked(m_clipboard, m_settings.clipboard);
    set_checked(m_keep_awake, m_settings.keep_awake);
    set_checked(m_never_enlarge, m_settings.never_enlarge);
    set_checked(m_match_display, m_settings.quality.match_display);
    set_checked(m_full_colour, m_settings.quality.full_colour);
}

void ConnectWindow::apply_fonts() {
    m_title_font = ui::create_font(dpi(), k_title_points, true);
    m_body_font = ui::create_font(dpi(), k_body_points);
    ui::set_font(m_title, m_title_font.get());
    for (HWND control : {
             m_address_label,
             m_address,
             m_pin_label,
             m_pin,
             m_audio,
             m_clipboard,
             m_keep_awake,
             m_never_enlarge,
             m_match_display,
             m_full_colour,
             m_connect,
             m_status,
         }) {
        ui::set_font(control, m_body_font.get());
    }
    m_quality.set_font(m_body_font.get());
}

// Layout coordinates in DIPs, top to bottom; naming each would add noise without meaning.
// NOLINTBEGIN(readability-magic-numbers)
void ConnectWindow::layout() const {
    const int left = scale(24);
    const int field_left = scale(130);
    const int field_width = scale(k_width - 130 - 24);
    ui::move(m_title, left, scale(20), scale(k_width - 48), scale(28));
    ui::move(m_address_label, left, scale(72), scale(100), scale(22));
    ui::move(m_address, field_left, scale(68), field_width, scale(28));
    ui::move(m_pin_label, left, scale(112), scale(100), scale(22));
    ui::move(m_pin, field_left, scale(108), field_width, scale(28));
    m_quality.layout(left, field_left, field_width, scale(148), dpi());
    ui::move(m_audio, field_left, scale(258), field_width, scale(24));
    ui::move(m_clipboard, field_left, scale(286), field_width, scale(24));
    ui::move(m_keep_awake, field_left, scale(314), field_width, scale(24));
    ui::move(m_never_enlarge, field_left, scale(342), field_width, scale(24));
    ui::move(m_match_display, field_left, scale(370), field_width, scale(24));
    ui::move(m_full_colour, field_left, scale(398), field_width, scale(24));
    ui::move(m_connect, field_left, scale(436), scale(128), scale(34));
    ui::move(m_status, left, scale(486), scale(k_width - 48), scale(48));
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
    const auto address = net::parse_ipv4(ui::get_text(m_address));
    if (!address) {
        set_status("That PC address is not valid. It looks like 192.168.1.20.");
        SetFocus(m_address);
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

void ConnectWindow::on_keep_awake_clicked() {
    m_settings.keep_awake = is_checked(m_keep_awake);
    save_settings(m_settings);
    m_controller->set_keep_awake(m_settings.keep_awake);
}

void ConnectWindow::on_audio_clicked() {
    m_settings.audio = is_checked(m_audio);
    save_settings(m_settings);
    m_controller->set_audio(m_settings.audio);
}

void ConnectWindow::on_clipboard_clicked() {
    m_settings.clipboard = is_checked(m_clipboard);
    save_settings(m_settings);
    m_controller->set_clipboard(m_settings.clipboard);
}

void ConnectWindow::on_enlarge_clicked() {
    m_settings.never_enlarge = is_checked(m_never_enlarge);
    save_settings(m_settings);
    m_controller->set_enlarge(!m_settings.never_enlarge); // applies to a running stream too
}

void ConnectWindow::on_match_display_clicked() {
    m_settings.quality.match_display = is_checked(m_match_display);
    save_settings(m_settings);
}

void ConnectWindow::on_full_colour_clicked() {
    m_settings.quality.full_colour = is_checked(m_full_colour);
    save_settings(m_settings);
}

void ConnectWindow::show_stage(SessionController::Stage stage) {
    using Stage = SessionController::Stage;
    const bool idle = stage == Stage::Idle;
    const bool in_session = stage == Stage::Connected || stage == Stage::Reconnecting;
    EnableWindow(m_address, idle ? TRUE : FALSE);
    EnableWindow(m_pin, idle ? TRUE : FALSE);
    m_quality.enable(idle);
    EnableWindow(m_audio, idle ? TRUE : FALSE); // applies when connecting
    EnableWindow(m_clipboard, idle ? TRUE : FALSE);
    EnableWindow(m_match_display, idle ? TRUE : FALSE);
    EnableWindow(m_full_colour, idle ? TRUE : FALSE);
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

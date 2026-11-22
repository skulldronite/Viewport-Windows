#include "client/ui/connect_window.hpp"

#include <windows.h>

#include <format>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

#include "client/stream_player.hpp"
#include "client/video/video_device.hpp"
#include "common/error.hpp"
#include "common/log.hpp"
#include "crypto/pin.hpp"
#include "net/endpoint.hpp"
#include "protocol/constants.hpp"
#include "protocol/control_messages.hpp"
#include "session/client_session.hpp"
#include "ui/controls.hpp"
#include "ui/window.hpp"

namespace viewport::client {

namespace {

constexpr UINT k_connect_finished = WM_APP + 1;
constexpr UINT k_session_event = WM_APP + 2;
constexpr UINT k_stream_closed = WM_APP + 3;
constexpr int k_connect_id = 101;
constexpr int k_max_address_length = 15; // "255.255.255.255"

// Layout in device-independent pixels (100% scaling).
constexpr int k_width = 420;
constexpr int k_height = 270;
constexpr int k_title_points = 13;
constexpr int k_body_points = 10;
constexpr std::uint8_t k_default_frame_rate = 60;
#ifdef VIEWPORT_DEBUG_FORCE_H264
/// Debugging build (see VIEWPORT_DEBUG_FORCE_H264): always H.264, to compare codecs.
constexpr auto k_codec_preference = protocol::CodecPreference::H264;
#else
constexpr auto k_codec_preference = protocol::CodecPreference::Automatic;
#endif
constexpr std::uint32_t k_kbps_per_mbps = 1000;
constexpr std::uint32_t k_kbps_per_tenth_mbps = 100;

[[nodiscard]] std::string_view codec_name(protocol::Codec codec) noexcept {
    return codec == protocol::Codec::Hevc ? "H.265" : "H.264";
}

/// What the client asks for: its own screen size (physical pixels; the process is per-monitor
/// DPI aware), in a codec its GPU decodes, at the bitrate the host picks for that stream.
[[nodiscard]] protocol::StreamRequest default_request(const DecoderSupport& decoders) noexcept {
    return protocol::StreamRequest{
        .preference = k_codec_preference,
        .decodes_h264 = decoders.h264,
        .decodes_hevc = decoders.hevc_main,
        .width = static_cast<std::uint16_t>(GetSystemMetrics(SM_CXSCREEN)),
        .height = static_cast<std::uint16_t>(GetSystemMetrics(SM_CYSCREEN)),
        .frame_rate = k_default_frame_rate,
        .bitrate_kbps = protocol::k_automatic_bitrate,
    };
}

} // namespace

ConnectWindow::ConnectWindow() : m_mailbox{[this] { post(k_session_event); }} {}

Result<std::unique_ptr<ConnectWindow>> ConnectWindow::create() {
    // Private constructor, so std::make_unique cannot be used.
    std::unique_ptr<ConnectWindow> window{new ConnectWindow{}};
    const Creation creation{
        .class_name = L"Viewport.ConnectWindow",
        .title = L"Viewport",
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
    // Stop the session and any connect attempt while every member they report into is alive.
    m_player.reset();
    m_session.reset();
    if (m_connect_worker.joinable()) {
        m_connect_worker.join();
    }
    // A session that finished connecting but was never collected reports into the mailbox when
    // destroyed; do it now, while the mailbox and the post target are certainly alive.
    m_connect_result.reset();
}

void ConnectWindow::show(int show_command) const noexcept {
    ShowWindow(handle(), show_command);
    UpdateWindow(handle());
}

std::optional<LRESULT> ConnectWindow::on_message(UINT message, WPARAM wparam, LPARAM lparam) {
    switch (message) {
        case WM_CREATE:
            m_post_target.store(handle(), std::memory_order_release);
            create_controls();
            apply_fonts();
            layout();
            set_stage(Stage::Idle);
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
            if (LOWORD(wparam) == k_connect_id && HIWORD(wparam) == BN_CLICKED) {
                on_connect_clicked();
                return 0;
            }
            return std::nullopt;
        case k_connect_finished:
            on_connect_finished();
            return 0;
        case k_session_event:
            on_session_event();
            return 0;
        case k_stream_closed:
            if (m_stage == Stage::Connected) {
                end_session(); // its disconnected event sets the status
            }
            return 0;
        case WM_CLOSE:
            DestroyWindow(handle());
            return 0;
        case WM_DESTROY:
            m_post_target.store(nullptr, std::memory_order_release);
            m_player.reset();
            m_session.reset();
            PostQuitMessage(0);
            return 0;
        default:
            return std::nullopt;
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
    m_connect = ui::create_control(
        parent, L"BUTTON", "Connect", BS_DEFPUSHBUTTON | WS_TABSTOP, k_connect_id
    );
    m_status = ui::create_control(parent, L"STATIC", "", SS_LEFT | SS_NOPREFIX, 0);

    SendMessageW(m_address, EM_SETLIMITTEXT, k_max_address_length, 0);
    SendMessageW(m_pin, EM_SETLIMITTEXT, crypto::k_pin_digits, 0);
}

void ConnectWindow::apply_fonts() {
    m_title_font = ui::create_font(dpi(), k_title_points, true);
    m_body_font = ui::create_font(dpi(), k_body_points);
    ui::set_font(m_title, m_title_font.get());
    for (HWND control : {m_address_label, m_address, m_pin_label, m_pin, m_connect, m_status}) {
        ui::set_font(control, m_body_font.get());
    }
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
    ui::move(m_connect, field_left, scale(154), scale(128), scale(34));
    ui::move(m_status, left, scale(204), scale(k_width - 48), scale(48));
}
// NOLINTEND(readability-magic-numbers)

void ConnectWindow::on_connect_clicked() {
    if (m_stage == Stage::Connected) {
        end_session(); // its disconnected event updates the status
        return;
    }
    if (m_stage != Stage::Idle) {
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

    set_stage(Stage::Connecting);
    set_status(std::format("Connecting to {}...", net::to_string(*address)));
    if (m_connect_worker.joinable()) {
        m_connect_worker.join();
    }
    const net::Endpoint host{.address = *address, .port = protocol::k_default_port};
    // The previous session is gone, so nothing it reported may apply to the next one.
    m_mailbox.clear();
    auto events = m_mailbox.events();
    m_connect_worker = std::jthread{[this, host, pin = *pin, events = std::move(events)] mutable {
        auto result = open_connection(host, pin, std::move(events));
        {
            const std::scoped_lock lock{m_mutex};
            m_connect_result = std::move(result);
        }
        post(k_connect_finished);
    }};
}

Result<ConnectWindow::Connection> ConnectWindow::open_connection(
    const net::Endpoint& host, const crypto::Pin& pin, session::ClientSessionEvents events
) {
    auto device = create_video_device();
    if (!device) {
        log::error("no video device: {}", device.error().describe());
        return make_unexpected(
            ErrorKind::Unsupported, "This computer's graphics cannot show the video stream."
        );
    }
    if (!device->decoders.h264 && !device->decoders.hevc_main) {
        return make_unexpected(
            ErrorKind::Unsupported,
            "This computer's graphics cannot decode H.264 or H.265 video in hardware."
        );
    }
    auto session = session::ClientSession::connect(
        host, pin, default_request(device->decoders), std::move(events)
    );
    if (!session) {
        return std::unexpected{std::move(session.error())};
    }
    return Connection{.session = std::move(*session), .device = std::move(*device)};
}

void ConnectWindow::on_connect_finished() {
    std::optional<Result<Connection>> result;
    {
        const std::scoped_lock lock{m_mutex};
        result.swap(m_connect_result);
    }
    if (!result) {
        return;
    }
    if (!*result) {
        set_stage(Stage::Idle);
        set_status(result->error().message());
        return;
    }
    m_session = std::move((*result)->session);
    m_device = std::move((*result)->device);
    set_stage(Stage::Connected);
    set_status(
        std::format(
            "Connected to {}. Waiting for the video stream...",
            net::to_string(m_session->host().address)
        )
    );
    on_session_event(); // the session may have reported before this message arrived
}

void ConnectWindow::on_session_event() {
    if (m_stage == Stage::Connecting) {
        return; // keep it for on_connect_finished, which has the session
    }
    auto mail = m_mailbox.take();
    if (mail.ended) {
        end_session();
    } else {
        if (mail.stream_started && m_stage == Stage::Connected && !m_player) {
            start_stream(*mail.stream_started);
        }
        update_cursor(mail);
    }
    if (mail.status) {
        set_status(*mail.status);
    }
}

void ConnectWindow::update_cursor(SessionMailbox::Mail& mail) {
    if (mail.cursor_shape) {
        m_cursor = std::move(mail.cursor_shape);
        if (m_player) {
            m_player->set_cursor(*m_cursor);
        }
    }
    if (mail.cursor_visible) {
        m_cursor_visible = *mail.cursor_visible;
        if (m_player) {
            m_player->set_cursor_visible(m_cursor_visible);
        }
    }
}

void ConnectWindow::start_stream(const protocol::StreamStarted& stream) {
    auto player =
        StreamPlayer::start(m_device, *m_session, m_session->take_datagram_keys(), stream, [this] {
            post(k_stream_closed);
        });
    if (!player) {
        log::error("cannot play the stream: {}", player.error().describe());
        end_session();
        m_mailbox.discard_status(); // ending reported a generic reason; this one is more useful
        set_status("The video stream could not be shown. Details are in the log.");
        return;
    }
    m_player = std::move(*player);
    if (m_cursor) {
        m_player->set_cursor(*m_cursor);
    }
    m_player->set_cursor_visible(m_cursor_visible);
    set_status(
        std::format(
            "Showing {} video, {} x {} at {} fps, {}.{} Mbps.",
            codec_name(stream.codec),
            stream.width,
            stream.height,
            stream.frame_rate,
            stream.bitrate_kbps / k_kbps_per_mbps,
            stream.bitrate_kbps % k_kbps_per_mbps / k_kbps_per_tenth_mbps
        )
    );
    ShowWindow(handle(), SW_HIDE);
}

void ConnectWindow::end_session() {
    m_player.reset();
    m_session.reset();
    m_device = {};
    m_cursor.reset();
    m_cursor_visible = true;
    set_stage(Stage::Idle);
    if (IsWindowVisible(handle()) == FALSE) {
        ShowWindow(handle(), SW_SHOW);
        SetForegroundWindow(handle());
    }
}

void ConnectWindow::set_stage(Stage stage) {
    m_stage = stage;
    const bool idle = stage == Stage::Idle;
    EnableWindow(m_address, idle ? TRUE : FALSE);
    EnableWindow(m_pin, idle ? TRUE : FALSE);
    EnableWindow(m_connect, stage == Stage::Connecting ? FALSE : TRUE);
    ui::set_text(m_connect, stage == Stage::Connected ? "Disconnect" : "Connect");
}

void ConnectWindow::set_status(const std::string& text) const {
    ui::set_text(m_status, text);
}

void ConnectWindow::post(UINT message) const noexcept {
    if (HWND target = m_post_target.load(std::memory_order_acquire); target != nullptr) {
        PostMessageW(target, message, 0, 0);
    }
}

} // namespace viewport::client

#include "host/app.hpp"

#include <windows.h>

#include <combaseapi.h>

#include <wil/resource.h>

#include <array>
#include <atomic>
#include <filesystem>
#include <format>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "common/error.hpp"
#include "common/log.hpp"
#include "common/text.hpp"
#include "common/version.hpp"
#include "host/broker/firewall.hpp"
#include "host/broker/host_media.hpp"
#include "host/broker/stream_config.hpp"
#include "host/desktop.hpp"
#include "host/display/display_matcher.hpp"
#include "host/drop/app_identity.hpp"
#include "host/drop/drop_tile.hpp"
#include "host/shared_clipboard.hpp"
#include "host/ui/host_window.hpp"
#include "host/video/pointer_shape.hpp"
#include "net/endpoint.hpp"
#include "net/winsock.hpp"
#include "protocol/constants.hpp"
#include "protocol/control_messages.hpp"
#include "session/host_server.hpp"
#include "ui/controls.hpp"

namespace viewport::host {

namespace {

constexpr std::string_view k_title = "Viewport Host";

#ifdef VIEWPORT_DEV_UNELEVATED_HOST
/// Development build (see VIEWPORT_DEV_UNELEVATED_HOST): loopback only, firewall untouched.
constexpr bool k_development_build = true;
#else
constexpr bool k_development_build = false;
#endif

void start_logging() {
    auto directory = log::default_log_directory();
    if (!directory) {
        return;
    }
    if (auto started = log::start_file_logging(*directory, L"host"); !started) {
        log::warning("file logging unavailable: {}", started.error().describe());
    }
}

[[nodiscard]] std::filesystem::path executable_path() {
    std::array<wchar_t, 32'768> buffer{}; // the long-path maximum
    const DWORD length =
        GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    return std::filesystem::path{std::wstring_view{buffer.data(), length}};
}

/// The primary display in physical pixels (the process is per-monitor DPI aware).
[[nodiscard]] SourceSize primary_display_size() noexcept {
    return SourceSize{
        .width = static_cast<std::uint16_t>(GetSystemMetrics(SM_CXSCREEN)),
        .height = static_cast<std::uint16_t>(GetSystemMetrics(SM_CYSCREEN)),
    };
}

/// Gives the screen the client's size and zoom if it asked for that, else puts the screen back.
void match_display(
    std::optional<DisplayMatcher>& matcher, HostWindow& view, const protocol::StreamRequest& request
) {
    if (!matcher) {
        return;
    }
    if (request.display_scale_percent == 0) {
        matcher->restore();
        return;
    }
    if (auto applied = matcher->apply(request.width, request.height, request.display_scale_percent);
        !applied) {
        log::warning("screen not matched: {}", applied.error().describe());
        view.show_event("The screen was not changed: " + applied.error().message());
    }
}

/// Tells the client how the host's mouse pointer looks now.
void send_pointer(session::HostServer& server, const PointerUpdate& pointer) {
    if (pointer.shape) {
        if (auto sent = server.send_to_client(*pointer.shape); !sent) {
            log::debug("cursor shape not sent: {}", sent.error().describe());
        }
    }
    if (pointer.visible) {
        const protocol::CursorVisibility visibility{.visible = *pointer.visible};
        if (auto sent = server.send_to_client(visibility); !sent) {
            log::debug("cursor visibility not sent: {}", sent.error().describe());
        }
    }
}

/// Starts the video the client asked for; returns the stream as configured. If it cannot start,
/// the client is told what it would have been and why there is no picture.
[[nodiscard]] protocol::StreamStarted start_video(
    HostMedia& media, HostWindow& view, const protocol::StreamRequest& request, SourceSize source
) {
    auto started = media.start_video(request, source);
    if (started) {
        return *started;
    }
    log::error("video could not start: {}", started.error().describe());
    view.show_event("Video could not start: " + started.error().message());
    constexpr EncoderSupport k_any{.h264 = true, .hevc = true};
    protocol::StreamStarted stream = choose_stream(
        request, source, choose_codec(request, k_any).value_or(protocol::Codec::H264)
    );
    stream.video_problem = started.error().message();
    return stream;
}

/// Starts or stops sending the PC's sound as the client asked; true if it is being sent.
[[nodiscard]] bool configure_audio(HostMedia& media, HostWindow& view, bool wanted) {
    if (!wanted) {
        media.stop_audio();
        return false;
    }
    if (auto started = media.start_audio(); !started) {
        log::error("audio could not start: {}", started.error().describe());
        view.show_event("Sound could not start: " + started.error().message());
        return false;
    }
    return true;
}

[[nodiscard]] int run_message_loop(HWND window) {
    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        if (IsDialogMessageW(window, &message) == FALSE) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }
    return static_cast<int>(message.wParam);
}

/// This PC's name, as Windows shows it; empty if it cannot be read.
[[nodiscard]] std::string computer_name() {
    std::array<wchar_t, MAX_PATH> name{};
    auto length = static_cast<DWORD>(name.size());
    if (GetComputerNameExW(ComputerNamePhysicalDnsHostname, name.data(), &length) == FALSE) {
        return {};
    }
    return to_utf8(std::wstring_view{name.data(), length}).value_or("");
}

/// The tile things are dragged onto, shown while a laptop is connected.
void show_tile(drop::DropTile& tile, HostWindow& view, bool own_icon) {
    if (auto shown = tile.show(own_icon); !shown) {
        log::warning("no drop tile: {}", shown.error().describe());
        view.show_event("Files cannot be dragged to the other PC: " + shown.error().message());
    }
}

void lock_pc(HostWindow& view) {
    if (LockWorkStation() == FALSE) {
        const Error error = last_win32_error("LockWorkStation");
        view.show_event("The PC could not be locked: " + error.message());
    }
}

} // namespace

int run_broker(int show_command, bool helper_requested) {
    ui::harden_process();
    start_logging();
    log::info("Viewport Host {} starting", k_version);

    const wil::unique_mutex_nothrow single_instance{
        CreateMutexW(nullptr, FALSE, L"Global\\Viewport.Host")
    };
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        ui::show_error(nullptr, k_title, "Viewport Host is already running.");
        return 1;
    }

    const auto com = wil::CoInitializeEx_failfast(COINIT_APARTMENTTHREADED);
    auto winsock = net::WinsockSession::start();
    if (!winsock) {
        ui::show_error(nullptr, k_title, winsock.error().describe());
        return 1;
    }

    // Kept alive for the whole run; destroyed (rule removed) on the way out.
    std::optional<FirewallRule> firewall;
    if (k_development_build) {
        log::warning("development build: loopback only, firewall left untouched");
    } else if (auto rule = FirewallRule::add(executable_path(), protocol::k_default_port)) {
        firewall.emplace(std::move(*rule));
    } else {
        log::error("firewall rule not added: {}", rule.error().describe());
        ui::show_error(
            nullptr,
            k_title,
            std::format(
                "Windows Firewall could not be configured, so the other PC may not be able to "
                "connect.\n\n{}",
                rule.error().describe()
            )
        );
    }

    const auto addresses = net::preferred_addresses(
        net::local_ipv4_addresses().value_or(std::vector<net::LocalAddress>{})
    );

    drop::use_app_identity(); // before the first window: the drop tile shares its icon

    // The window must outlive the server: the server's callbacks update it. Atomic: the pointer
    // sink reads it on the streamer thread.
    std::atomic<session::HostServer*> server_ref{nullptr};
    auto window = HostWindow::create(
        HostWindow::Actions{
            .new_pin =
                [&server_ref] {
                    if (auto* const server = server_ref.load(); server != nullptr) {
                        server->new_pin();
                    }
                },
            .disconnect =
                [&server_ref] {
                    if (auto* const server = server_ref.load(); server != nullptr) {
                        server->disconnect_client();
                    }
                },
        },
        addresses
    );
    if (!window) {
        ui::show_error(nullptr, k_title, window.error().describe());
        return 1;
    }
    HostWindow& view = **window;

    const net::BindScope scope =
        k_development_build ? net::BindScope::LoopbackOnly : net::BindScope::AnyInterface;
    // Capture, sound and input; declared before the media socket that drives it.
    Desktop desktop{DesktopOptions{
        .executable = executable_path(),
        .development = k_development_build,
        .helper_requested = helper_requested,
    }};
    if (!desktop.warning().empty()) {
        ui::show_error(
            view.handle(),
            k_title,
            std::format(
                "Windows that run as administrator, sign-in prompts and the lock screen cannot "
                "be controlled from the other PC this time.\n\n{}",
                desktop.warning()
            )
        );
    }
    // Video and other datagrams. Declared before the server, so it outlives the server's
    // callbacks that drive it.
    auto started_media = HostMedia::start(
        scope,
        protocol::k_default_port,
        desktop.engine(),
        // Video runs only during a session, which the server ends (and the video with it)
        // before it is destroyed, so the server outlives every call.
        [&server_ref](const PointerUpdate& pointer) {
            if (auto* const server = server_ref.load(); server != nullptr) {
                send_pointer(*server, pointer);
            }
        }
    );
    if (!started_media) {
        ui::show_error(view.handle(), k_title, started_media.error().describe());
        return 1;
    }
    HostMedia& media = **started_media;

    // Declared before the server, whose callbacks use it; it restores the screen on the way out.
    std::optional<DisplayMatcher> matcher;
    if (auto note = default_restore_note()) {
        matcher.emplace(std::move(*note));
    } else {
        log::warning("screen matching unavailable: {}", note.error().describe());
    }

    // Declared before the server, whose callbacks use it.
    SharedClipboard clipboard{[&server_ref](const protocol::ClipboardChunk& chunk) {
        auto* const server = server_ref.load();
        return server != nullptr && server->send_to_client(chunk).has_value();
    }};

    drop::DropTile tile{
        executable_path().replace_filename(L"ViewportDropTile.exe"),
        [&clipboard](std::uint32_t ticket, std::vector<std::filesystem::path> files) {
            return clipboard.drop(ticket, std::move(files));
        },
        [&clipboard](std::uint32_t ticket) { clipboard.cancel_drop(ticket); }
    };
    clipboard.report_drops_to(tile);

    session::HostServerEvents events{
        .pin_changed = [&view](const crypto::Pin& pin) { view.show_pin(pin); },
        .client_connected =
            [&view, &media](const net::Endpoint& client, session::SessionDatagramKeys keys) {
                media.begin_session(client.address, std::move(keys.send), std::move(keys.receive));
                view.show_connected(client);
            },
        .client_disconnected =
            [&view, &media, &matcher, &clipboard, &tile](const std::string& reason) {
                tile.hide();
                clipboard.stop();
                media.end_session(); // no further input from this session after this
                if (matcher) {
                    matcher->restore();
                }
                view.show_disconnected(reason);
            },
        .client_lost =
            [&view, &media, &clipboard, &tile](const net::Endpoint& client) {
                tile.hide();
                clipboard.stop();
                media.end_session(); // nothing is captured or sent while the laptop is away
                view.show_waiting(client);
            },
        .wrong_pin =
            [&view](const net::Endpoint& from) {
                view.show_event(
                    std::format("Wrong PIN entered on {}", net::to_string(from.address))
                );
            },
        .configure_stream =
            [&view, &media, &matcher, &clipboard, &tile](const protocol::StreamRequest& request) {
                clipboard.configure(request.clipboard, request.send_copies_at_once);
                // The laptop says here which taskbar icon the tile is to have.
                show_tile(tile, view, request.separate_tile_icon);
                match_display(matcher, view, request);
                // Read now: the line above may just have changed it.
                auto stream = start_video(media, view, request, primary_display_size());
                stream.audio = configure_audio(media, view, request.audio);
                stream.computer_name = computer_name();
                return stream;
            },
        .keyframe_requested = [&media] { media.request_keyframe(); },
        .secure_attention =
            [&desktop, &view] {
                if (auto sent = desktop.send_secure_attention(); !sent) {
                    view.show_event("Ctrl+Alt+Del could not be sent: " + sent.error().message());
                }
            },
        .clipboard_received =
            [&clipboard](const protocol::ClipboardChunk& chunk) { clipboard.receive(chunk); },
        .lock_requested = [&view] { lock_pc(view); },
        .bulk_connected = [&clipboard](
                              std::unique_ptr<session::ControlChannel> channel
                          ) { clipboard.connected(std::move(channel)); },
    };
    session::HostServerOptions options;
    options.scope = scope;
    auto server = session::HostServer::start(options, std::move(events));
    if (!server) {
        ui::show_error(view.handle(), k_title, server.error().describe());
        return 1;
    }
    server_ref.store(server->get());
    view.show_pin((*server)->pin());

    view.show(show_command);
    const int exit_code = run_message_loop(view.handle());

    server_ref.store(nullptr);
    tile.hide();
    clipboard.stop(); // its threads must not outlive the server they send through
    server->reset();  // stops the network thread before the window object goes away
    log::info("Viewport Host stopped");
    log::stop_file_logging();
    return exit_code;
}

} // namespace viewport::host

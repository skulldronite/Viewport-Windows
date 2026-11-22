#include "host/app.hpp"

#include <windows.h>

#include <combaseapi.h>

#include <wil/resource.h>

#include <array>
#include <filesystem>
#include <format>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "common/error.hpp"
#include "common/log.hpp"
#include "host/broker/firewall.hpp"
#include "host/broker/stream_config.hpp"
#include "host/input/input_injector.hpp"
#include "host/ui/host_window.hpp"
#include "host/video/host_media.hpp"
#include "net/endpoint.hpp"
#include "net/winsock.hpp"
#include "protocol/constants.hpp"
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

} // namespace

int run_broker(int show_command) {
    ui::harden_process();
    start_logging();
    log::info("Viewport Host starting");

    const wil::unique_mutex_nothrow single_instance{
        CreateMutexW(nullptr, FALSE, L"Local\\Viewport.Host")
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
                "Windows Firewall could not be configured, so the laptop may not be able to "
                "connect.\n\n{}",
                rule.error().describe()
            )
        );
    }

    const auto addresses = net::preferred_addresses(
        net::local_ipv4_addresses().value_or(std::vector<net::LocalAddress>{})
    );

    // The window must outlive the server: the server's callbacks update it.
    session::HostServer* server_ref = nullptr;
    auto window = HostWindow::create(
        HostWindow::Actions{
            .new_pin =
                [&server_ref] {
                    if (server_ref != nullptr) {
                        server_ref->new_pin();
                    }
                },
            .disconnect =
                [&server_ref] {
                    if (server_ref != nullptr) {
                        server_ref->disconnect_client();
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
    // Input from the client lands here; declared before the media socket that feeds it.
    InputInjector injector;
    // Video and other datagrams. Declared before the server, so it outlives the server's
    // callbacks that drive it.
    auto media = HostMedia::start(
        scope, protocol::k_default_port, [&injector](std::span<const protocol::InputEvent> input) {
            injector.apply(input);
        }
    );
    if (!media) {
        ui::show_error(view.handle(), k_title, media.error().describe());
        return 1;
    }
    HostMedia& video = **media;

    const SourceSize source = primary_display_size();
    session::HostServerEvents events{
        .pin_changed = [&view](const crypto::Pin& pin) { view.show_pin(pin); },
        .client_connected =
            [&view,
             &video,
             &injector](const net::Endpoint& client, session::SessionDatagramKeys keys) {
                video.begin_session(client.address, std::move(keys.send), std::move(keys.receive));
                injector.release_all(); // nothing held over from an earlier session
                view.show_connected(client);
            },
        .client_disconnected =
            [&view, &video, &injector](const std::string& reason) {
                video.end_session(); // no further input from this session after this
                injector.release_all();
                view.show_disconnected(reason);
            },
        .wrong_pin =
            [&view](const net::Endpoint& from) {
                view.show_event(
                    std::format("Wrong PIN entered on {}", net::to_string(from.address))
                );
            },
        .configure_stream =
            [source, &view, &video](const protocol::StreamRequest& request) {
                const auto stream = choose_stream(request, source);
                if (auto started = video.start_video(stream); !started) {
                    log::error("video could not start: {}", started.error().describe());
                    view.show_event("Video could not start: " + started.error().message());
                }
                return stream;
            },
        .keyframe_requested = [&video] { video.request_keyframe(); },
    };
    session::HostServerOptions options;
    options.scope = scope;
    auto server = session::HostServer::start(options, std::move(events));
    if (!server) {
        ui::show_error(view.handle(), k_title, server.error().describe());
        return 1;
    }
    server_ref = server->get();
    view.show_pin((*server)->pin());

    view.show(show_command);
    const int exit_code = run_message_loop(view.handle());

    server_ref = nullptr;
    server->reset(); // stops the network thread before the window object goes away
    log::info("Viewport Host stopped");
    log::stop_file_logging();
    return exit_code;
}

} // namespace viewport::host

#include "client/app.hpp"

#include <windows.h>

#include <ole2.h>

#include <wil/resource.h>

#include <string_view>

#include "client/ui/connect_window.hpp"
#include "common/log.hpp"
#include "common/version.hpp"
#include "net/winsock.hpp"
#include "ui/controls.hpp"

namespace viewport::client {

namespace {

constexpr std::string_view k_title = "Viewport";

void start_logging() {
    auto directory = log::default_log_directory();
    if (!directory) {
        return;
    }
    if (auto started = log::start_file_logging(*directory, L"client"); !started) {
        log::warning("file logging unavailable: {}", started.error().describe());
    }
}

[[nodiscard]] int run_message_loop(HWND window) {
    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        // IsDialogMessage gives Tab navigation and Enter for the default (Connect) button.
        if (IsDialogMessageW(window, &message) == FALSE) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }
    return static_cast<int>(message.wParam);
}

} // namespace

int run_client(int show_command) {
    // For drag and drop onto the stream window.
    const bool ole = SUCCEEDED(OleInitialize(nullptr));
    const auto uninitialize = wil::scope_exit([ole] {
        if (ole) {
            OleUninitialize();
        }
    });
    ui::harden_process();
    start_logging();
    log::info("Viewport client {} starting", k_version);

    auto winsock = net::WinsockSession::start();
    if (!winsock) {
        ui::show_error(nullptr, k_title, winsock.error().describe());
        return 1;
    }

    auto window = ConnectWindow::create();
    if (!window) {
        ui::show_error(nullptr, k_title, window.error().describe());
        return 1;
    }
    (*window)->show(show_command);
    const int exit_code = run_message_loop((*window)->handle());

    window->reset();
    log::info("Viewport client stopped");
    log::stop_file_logging();
    return exit_code;
}

} // namespace viewport::client

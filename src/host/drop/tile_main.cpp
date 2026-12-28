// ViewportDropTile: the small window files are dragged onto to send them to the laptop. It
// runs as the ordinary user (see drop_tile.hpp) and only passes the dropped paths on; its one
// arguments are the pipe to pass them to and, for a taskbar icon of its own, "own-icon".

#include <windows.h>

#include <ole2.h>
#include <shellapi.h>

#include <wil/resource.h>

#include <array>
#include <bit>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "clipboard/drop_target.hpp"
#include "common/error.hpp"
#include "host/drop/app_identity.hpp"
#include "host/drop/dropped_paths.hpp"
#include "host/drop/tile_window.hpp"
#include "ui/controls.hpp"

namespace {

/// The purple icon in the tile's own resources; 1 is the Viewport icon every window has.
constexpr int k_own_icon_resource = 2;

/// Gives the window, and with it the taskbar button, the icon of its own.
void show_own_icon(HWND window) noexcept {
    const auto load = [](int width_metric, int height_metric) {
        return LoadImageW(
            GetModuleHandleW(nullptr),
            MAKEINTRESOURCEW(k_own_icon_resource),
            IMAGE_ICON,
            GetSystemMetrics(width_metric),
            GetSystemMetrics(height_metric),
            LR_DEFAULTCOLOR | LR_SHARED
        );
    };
    SendMessageW(window, WM_SETICON, ICON_BIG, std::bit_cast<LPARAM>(load(SM_CXICON, SM_CYICON)));
    SendMessageW(
        window, WM_SETICON, ICON_SMALL, std::bit_cast<LPARAM>(load(SM_CXSMICON, SM_CYSMICON))
    );
}

} // namespace
int WINAPI wWinMain(
    _In_ HINSTANCE /*instance*/,
    _In_opt_ HINSTANCE /*previous_instance*/,
    _In_ PWSTR /*command_line*/,
    _In_ int /*show_command*/
) {
    int count = 0;
    const wil::unique_hlocal_ptr<PWSTR> arguments{CommandLineToArgvW(GetCommandLineW(), &count)};
    if (!arguments || count < 2 || count > 3) {
        return 1;
    }
    const std::span<PWSTR> given{arguments.get(), static_cast<std::size_t>(count)};
    const bool own_icon =
        count == 3 && std::wstring_view{given.back()} == viewport::host::drop::k_own_icon_argument;
    if (FAILED(OleInitialize(nullptr))) {
        return 1;
    }
    const auto ole = wil::scope_exit([] { OleUninitialize(); });
    // The server may learn who connected, but not act as this process.
    const wil::unique_hfile pipe{CreateFileW(
        given.subspan(1).front(),
        GENERIC_WRITE,
        0,
        nullptr,
        OPEN_EXISTING,
        SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION,
        nullptr
    )};
    viewport::host::drop::use_app_identity(
        own_icon ? viewport::host::drop::k_send_app_user_model_id
                 : viewport::host::drop::k_app_user_model_id
    );
    viewport::host::drop::TileWindow tile{[&pipe](const std::vector<std::filesystem::path>& paths) {
        const std::wstring message = viewport::host::drop::write_dropped(paths);
        DWORD written = 0;
        if (!message.empty()) {
            WriteFile(
                pipe.get(),
                message.data(),
                static_cast<DWORD>(message.size() * sizeof(wchar_t)),
                &written,
                nullptr
            );
        }
    }};
    if (!pipe || !tile.create()) {
        return 1;
    }
    if (own_icon) {
        show_own_icon(tile.handle());
    }
    viewport::clipboard::DropRegistration registration;
    const auto accepting = registration.accept(
        tile.handle(),
        [&tile](const std::vector<std::filesystem::path>& files, POINT /*screen*/) {
            tile.take(files);
        },
        [&tile](bool hovering) { tile.set_hovering(hovering); }
    );
    if (!accepting) {
        return 1;
    }
    ShowWindow(tile.handle(), SW_SHOWNOACTIVATE);
    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        if (IsDialogMessageW(tile.handle(), &message) == FALSE) { // Tab between the buttons
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }
    return 0;
}

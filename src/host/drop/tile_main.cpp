// ViewportDropTile: the small window files are dragged onto to send them to the laptop. It
// runs as the ordinary user (see drop_tile.hpp) and only passes the dropped paths on; its one
// argument is the pipe to pass them to.

#include <windows.h>

#include <ole2.h>
#include <shellapi.h>

#include <wil/resource.h>

#include <filesystem>
#include <span>
#include <string>
#include <vector>

#include "clipboard/drop_target.hpp"
#include "host/drop/app_identity.hpp"
#include "host/drop/dropped_paths.hpp"

namespace {

constexpr int k_width = 260; ///< In DIPs, as is the height.
constexpr int k_height = 120;
constexpr int k_margin = 16;

LRESULT CALLBACK tile_procedure(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    switch (message) {
        case WM_PAINT: {
            PAINTSTRUCT paint{};
            auto* const context = BeginPaint(window, &paint);
            RECT area{};
            GetClientRect(window, &area);
            FillRect(context, &area, GetSysColorBrush(COLOR_WINDOW));
            SetBkMode(context, TRANSPARENT);
            SetTextColor(context, GetSysColor(COLOR_WINDOWTEXT));
            NONCLIENTMETRICSW metrics{};
            metrics.cbSize = sizeof(metrics);
            SystemParametersInfoForDpi(
                SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0, GetDpiForWindow(window)
            );
            const wil::unique_hfont font{CreateFontIndirectW(&metrics.lfMessageFont)};
            const auto previous = wil::SelectObject(context, font.get());
            InflateRect(&area, -k_margin, -k_margin);
            DrawTextW(
                context,
                L"Drop files or folders here to copy them to the laptop's Downloads folder.",
                -1,
                &area,
                DT_CENTER | DT_WORDBREAK
            );
            EndPaint(window, &paint);
            return 0;
        }
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
        default:
            return DefWindowProcW(window, message, wparam, lparam);
    }
}

[[nodiscard]] HWND create_tile(HINSTANCE instance) {
    const WNDCLASSW kind{
        .style = CS_HREDRAW | CS_VREDRAW,
        .lpfnWndProc = tile_procedure,
        .hInstance = instance,
        .hCursor = LoadCursorW(nullptr, IDC_ARROW),
        .lpszClassName = L"Viewport.DropTile",
    };
    RegisterClassW(&kind);
    const UINT dpi = GetDpiForSystem();
    const int width = MulDiv(k_width, static_cast<int>(dpi), USER_DEFAULT_SCREEN_DPI);
    const int height = MulDiv(k_height, static_cast<int>(dpi), USER_DEFAULT_SCREEN_DPI);
    RECT work{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    // In the corner of the work area, without taking the focus.
    return CreateWindowExW(
        0,
        kind.lpszClassName,
        L"Send To PC",
        WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
        work.right - width,
        work.bottom - height,
        width,
        height,
        nullptr,
        nullptr,
        instance,
        nullptr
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
    if (!arguments || count != 2) {
        return 1;
    }
    if (FAILED(OleInitialize(nullptr))) {
        return 1;
    }
    const auto ole = wil::scope_exit([] { OleUninitialize(); });
    // The server may learn who connected, but not act as this process.
    const wil::unique_hfile pipe{CreateFileW(
        std::span<PWSTR>{arguments.get(), 2}.back(),
        GENERIC_WRITE,
        0,
        nullptr,
        OPEN_EXISTING,
        SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION,
        nullptr
    )};
    viewport::host::drop::use_app_identity();
    auto* const window = pipe ? create_tile(GetModuleHandleW(nullptr)) : nullptr;
    if (window == nullptr) {
        return 1;
    }
    viewport::clipboard::DropRegistration registration;
    const auto accepting = registration.accept(
        window, [&pipe](const std::vector<std::filesystem::path>& files, POINT /*screen*/) {
            const std::wstring message = viewport::host::drop::write_dropped(files);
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
        }
    );
    if (!accepting) {
        return 1;
    }
    ShowWindow(window, SW_SHOWNOACTIVATE);
    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        DispatchMessageW(&message);
    }
    return 0;
}

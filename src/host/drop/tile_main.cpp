// ViewportDropTile: the small window files are dragged onto to send them to the laptop. It
// runs as the ordinary user (see drop_tile.hpp) and only passes the dropped paths on; its one
// argument is the pipe to pass them to.

#include <windows.h>

#include <ole2.h>
#include <shellapi.h>

#include <wil/resource.h>

#include <bit>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "clipboard/drop_target.hpp"
#include "common/error.hpp"
#include "host/drop/app_identity.hpp"
#include "host/drop/dropped_paths.hpp"
#include "ui/theme.hpp"
#include "ui/window.hpp"

namespace {

namespace theme = viewport::ui::theme;

constexpr int k_width = 250; ///< Of the client area, in DIPs, as are the two below.
constexpr int k_height = 80;
constexpr int k_margin = 16;

/// Themed like the other windows: its one label takes its colours from ui/theme.
class TileWindow final : public viewport::ui::Window {
public:
    /// Creates it, not yet shown, in the corner of the work area.
    [[nodiscard]] viewport::Status create() {
        const viewport::Status created = create_window({
            .class_name = L"Viewport.DropTile",
            .title = L"Send To PC",
            .style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN,
            .width_dips = k_width,
            .height_dips = k_height,
        });
        if (!created) {
            return created;
        }
        m_label = CreateWindowExW(
            0,
            L"STATIC",
            L"Drop files or folders here to copy them to the laptop's Downloads folder.",
            WS_CHILD | WS_VISIBLE | SS_CENTER,
            0,
            0,
            0,
            0,
            handle(),
            nullptr,
            GetModuleHandleW(nullptr),
            nullptr
        );
        if (m_label == nullptr) {
            return std::unexpected{viewport::last_win32_error("creating the tile's label")};
        }
        lay_out();
        theme::attach(handle());
        RECT frame{};
        RECT work{};
        if (GetWindowRect(handle(), &frame) != FALSE
            && SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0) != FALSE) {
            SetWindowPos(
                handle(),
                nullptr,
                work.right - (frame.right - frame.left),
                work.bottom - (frame.bottom - frame.top),
                0,
                0,
                SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE
            );
        }
        return {};
    }

protected:
    std::optional<LRESULT> on_message(UINT message, WPARAM wparam, LPARAM lparam) override {
        if (const auto themed = theme::on_message(handle(), message, wparam, lparam)) {
            return themed;
        }
        switch (message) {
            case WM_SIZE:
                lay_out();
                return 0;
            case WM_DPICHANGED: {
                const RECT& to = *std::bit_cast<const RECT*>(lparam);
                SetWindowPos(
                    handle(),
                    nullptr,
                    to.left,
                    to.top,
                    to.right - to.left,
                    to.bottom - to.top,
                    SWP_NOZORDER | SWP_NOACTIVATE
                );
                return 0;
            }
            case WM_DESTROY:
                RevokeDragDrop(handle()); // while the window still exists
                PostQuitMessage(0);
                return 0;
            default:
                return std::nullopt;
        }
    }

private:
    void lay_out() noexcept {
        if (m_label == nullptr) {
            return;
        }
        NONCLIENTMETRICSW metrics{};
        metrics.cbSize = sizeof(metrics);
        SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0, dpi());
        wil::unique_hfont font{CreateFontIndirectW(&metrics.lfMessageFont)};
        SendMessageW(m_label, WM_SETFONT, std::bit_cast<WPARAM>(font.get()), TRUE);
        m_font = std::move(font); // the old one goes once the label has the new one
        RECT area{};
        GetClientRect(handle(), &area);
        InflateRect(&area, -scale(k_margin), -scale(k_margin));
        SetWindowPos(
            m_label,
            nullptr,
            area.left,
            area.top,
            area.right - area.left,
            area.bottom - area.top,
            SWP_NOZORDER | SWP_NOACTIVATE
        );
    }

    HWND m_label = nullptr;
    wil::unique_hfont m_font;
};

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
    TileWindow tile;
    if (!pipe || !tile.create()) {
        return 1;
    }
    viewport::clipboard::DropRegistration registration;
    const auto accepting = registration.accept(
        tile.handle(), [&pipe](const std::vector<std::filesystem::path>& files, POINT /*screen*/) {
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
    ShowWindow(tile.handle(), SW_SHOWNOACTIVATE);
    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        DispatchMessageW(&message);
    }
    return 0;
}

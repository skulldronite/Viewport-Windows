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
#include <optional>
#include <span>
#include <string>
#include <string_view>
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
/// Thickness of the frame shown while something is dragged over the window.
constexpr int k_frame = 3;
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
            .resizable = true,
        });
        if (!created) {
            return created;
        }
        m_label = CreateWindowExW(
            0,
            L"STATIC",
            L"Drop files or folders here to copy them to the other PC's Downloads folder.",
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

    /// Shows or hides the frame that says a drop will be taken here.
    void set_hovering(bool hovering) noexcept {
        if (m_hovering != hovering) {
            m_hovering = hovering;
            InvalidateRect(handle(), nullptr, TRUE);
        }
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
            case WM_PAINT:
                paint();
                return 0;
            case WM_DESTROY:
                RevokeDragDrop(handle()); // while the window still exists
                PostQuitMessage(0);
                return 0;
            default:
                return std::nullopt;
        }
    }

    void on_scale_changed() override { lay_out(); }

private:
    void paint() noexcept {
        const auto painting = wil::BeginPaint(handle());
        if (!m_hovering) {
            return;
        }
        RECT area{};
        GetClientRect(handle(), &area);
        const wil::unique_hbrush brush{CreateSolidBrush(theme::accent())};
        for (int ring = 0; ring < scale(k_frame); ++ring) {
            FrameRect(painting.get(), &area, brush.get());
            InflateRect(&area, -1, -1);
        }
    }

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
        centre_vertically(area);
        SetWindowPos(
            m_label,
            nullptr,
            area.left,
            area.top,
            area.right - area.left,
            area.bottom - area.top,
            SWP_NOZORDER | SWP_NOACTIVATE
        );
        // A label repaints only what is newly uncovered, leaving text laid out the old way.
        RedrawWindow(handle(), nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
    }

    /// Shrinks rea to the height the text wraps to, in the middle of it.
    void centre_vertically(RECT& area) const noexcept {
        std::array<wchar_t, 128> text{};
        GetWindowTextW(m_label, text.data(), static_cast<int>(text.size()));
        const auto device = wil::GetDC(m_label);
        const auto selected = wil::SelectObject(device.get(), m_font.get());
        RECT needed{.left = 0, .top = 0, .right = area.right - area.left, .bottom = 0};
        DrawTextW(device.get(), text.data(), -1, &needed, DT_CALCRECT | DT_CENTER | DT_WORDBREAK);
        const LONG spare = (area.bottom - area.top) - needed.bottom;
        if (spare > 0) {
            area.top += spare / 2;
            area.bottom = area.top + needed.bottom;
        }
    }

    HWND m_label = nullptr;
    wil::unique_hfont m_font;
    bool m_hovering = false;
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
    TileWindow tile;
    if (!pipe || !tile.create()) {
        return 1;
    }
    if (own_icon) {
        show_own_icon(tile.handle());
    }
    viewport::clipboard::DropRegistration registration;
    const auto accepting = registration.accept(
        tile.handle(),
        [&pipe](const std::vector<std::filesystem::path>& files, POINT /*screen*/) {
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
        },
        [&tile](bool hovering) { tile.set_hovering(hovering); }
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

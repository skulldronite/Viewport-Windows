#include "host/drop/tile_window.hpp"

#include <windows.h>

#include <wil/resource.h>

#include <filesystem>
#include <optional>
#include <vector>

#include "common/error.hpp"
#include "host/drop/pick_items.hpp"
#include "ui/controls.hpp"
#include "ui/theme.hpp"
#include "ui/window.hpp"

namespace viewport::host::drop {

namespace {

namespace theme = ui::theme;

constexpr int k_width = 320; ///< Device-independent pixels.
constexpr int k_height = 120;
constexpr int k_margin = 16;
constexpr int k_font_points = 9;
constexpr int k_gap = 8;
constexpr int k_button_height = 28;
/// Thickness of the frame shown while something is dragged over the window.
constexpr int k_frame = 3;

constexpr int k_add_files_id = 101;
constexpr int k_add_folder_id = 102;

} // namespace

Status TileWindow::create() {
    constexpr DWORD k_style =
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
    if (auto made = create_window({
            .class_name = L"Viewport.DropTile",
            .title = L"Send To PC",
            .style = k_style,
            .ex_style = 0,
            .width_dips = k_width,
            .height_dips = k_height,
            .resizable = true,
        });
        !made) {
        return made;
    }
    create_controls();
    RECT work{};
    RECT window{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    GetWindowRect(handle(), &window);
    SetWindowPos(
        handle(),
        nullptr,
        work.right - (window.right - window.left) - scale(k_margin),
        work.bottom - (window.bottom - window.top) - scale(k_margin),
        0,
        0,
        SWP_NOSIZE | SWP_NOZORDER
    );
    return {};
}

void TileWindow::create_controls() {
    m_label = ui::create_control(
        handle(),
        L"STATIC",
        "Drop files or folders here to copy them to the other PC's Downloads folder.",
        SS_CENTER,
        0
    );
    constexpr DWORD k_button = BS_PUSHBUTTON | WS_TABSTOP;
    m_add_files = ui::create_control(handle(), L"BUTTON", "Add files", k_button, k_add_files_id);
    m_add_folder = ui::create_control(handle(), L"BUTTON", "Add folder", k_button, k_add_folder_id);
    lay_out();
    theme::attach(handle());
}

void TileWindow::take(const std::vector<std::filesystem::path>& paths) {
    if (!paths.empty()) {
        m_send(paths);
    }
}

void TileWindow::set_hovering(bool hovering) noexcept {
    if (m_hovering != hovering) {
        m_hovering = hovering;
        InvalidateRect(handle(), nullptr, TRUE);
    }
}

std::optional<LRESULT> TileWindow::on_message(UINT message, WPARAM wparam, LPARAM lparam) {
    if (const auto themed = theme::on_message(handle(), message, wparam, lparam)) {
        return themed;
    }
    switch (message) {
        case WM_SIZE:
            lay_out();
            return 0;
        case WM_COMMAND:
            command(LOWORD(wparam));
            return 0;
        case WM_PAINT:
            paint();
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
        default:
            return std::nullopt;
    }
}

void TileWindow::command(int id) {
    if (id == k_add_files_id) {
        take(pick_items(handle(), Pick::Files));
    } else if (id == k_add_folder_id) {
        take(pick_items(handle(), Pick::Folders));
    }
}

void TileWindow::paint() noexcept {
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

void TileWindow::lay_out() noexcept {
    if (m_label == nullptr) {
        return;
    }
    m_font = ui::create_font(dpi(), k_font_points);
    for (HWND control : {m_label, m_add_files, m_add_folder}) {
        ui::set_font(control, m_font.get());
    }
    RECT client{};
    GetClientRect(handle(), &client);
    const int margin = scale(k_margin);
    const int gap = scale(k_gap);
    const int button = scale(k_button_height);
    const int width = client.right - (2 * margin);
    const int half = (width - gap) / 2;
    const int top = client.bottom - margin - button;
    ui::move(m_label, margin, margin, width, top - gap - margin);
    ui::move(m_add_files, margin, top, half, button);
    ui::move(m_add_folder, margin + half + gap, top, width - half - gap, button);
}

} // namespace viewport::host::drop

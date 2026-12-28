#include "host/drop/tile_window.hpp"

#include <windows.h>

#include <wil/resource.h>

#include <bit>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <vector>

#include "common/error.hpp"
#include "host/drop/close_prompt.hpp"
#include "host/drop/pick_items.hpp"
#include "host/drop/tile_messages.hpp"
#include "ui/confirm.hpp"
#include "ui/controls.hpp"
#include "ui/theme.hpp"
#include "ui/window.hpp"

namespace viewport::host::drop {

namespace {

namespace theme = ui::theme;

constexpr int k_width = 360; ///< Device-independent pixels.
constexpr int k_height = 340;
constexpr int k_margin = 16;
constexpr int k_font_points = 9;
constexpr int k_gap = 8;
constexpr int k_button_height = 28;
/// Thickness of the frame shown while something is dragged over the window.
constexpr int k_frame = 3;

constexpr int k_add_files_id = 101;
constexpr int k_add_folder_id = 102;
constexpr int k_send_id = 103;
constexpr int k_list_id = 104;
constexpr int k_cancel_id = 105;
constexpr int k_at_once_id = 106;
constexpr int k_log_id = 107;

constexpr UINT k_measured_message = WM_APP + 1;
constexpr UINT k_heard_message = WM_APP + 2;

constexpr int k_status_height = 16;
constexpr int k_check_height = 20;
constexpr int k_bar_height = 6;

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
    m_measurer.start(handle(), k_measured_message);
    m_pipe.listen(handle(), k_heard_message);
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
    m_hint = ui::create_control(
        handle(),
        L"STATIC",
        "Drop files or folders here, or add them with the buttons, to copy them to the other "
        "PC's Downloads folder.",
        SS_CENTER,
        0
    );
    constexpr DWORD k_button = BS_PUSHBUTTON | WS_TABSTOP;
    m_add_files = ui::create_control(handle(), L"BUTTON", "Add files", k_button, k_add_files_id);
    m_add_folder = ui::create_control(handle(), L"BUTTON", "Add folder", k_button, k_add_folder_id);
    m_show_log = ui::create_control(handle(), L"BUTTON", "Log", k_button, k_log_id);
    m_list.create(handle(), k_list_id);
    m_at_once = ui::create_control(
        handle(),
        L"BUTTON",
        "Send dragged files immediately",
        BS_AUTOCHECKBOX | WS_TABSTOP,
        k_at_once_id
    );
    m_settings = load_tile_settings(m_settings_file);
    SendMessageW(
        m_at_once, BM_SETCHECK, m_settings.send_dragged_at_once ? BST_CHECKED : BST_UNCHECKED, 0
    );
    m_send_button = ui::create_control(
        handle(), L"BUTTON", "Send to PC", BS_DEFPUSHBUTTON | WS_TABSTOP, k_send_id
    );
    m_cancel =
        ui::create_control(handle(), L"BUTTON", "Cancel", BS_PUSHBUTTON | WS_TABSTOP, k_cancel_id);
    m_status = ui::create_control(handle(), L"STATIC", "", SS_LEFTNOWORDWRAP, 0);
    lay_out();
    ui::order_tabs_by_position(handle());
    theme::attach(handle());
    show_items();
    show_progress();
}

void TileWindow::dragged(const std::vector<std::filesystem::path>& paths) {
    if (!m_settings.send_dragged_at_once) {
        take(paths);
    } else if (!paths.empty()) {
        send(paths, false); // the list stays as it is
    }
}

void TileWindow::take(const std::vector<std::filesystem::path>& paths) {
    for (const auto& path : paths) {
        if (m_items.add(path)) {
            m_measurer.add(path);
        }
    }
    show_items();
    report_list();
}

void TileWindow::remove(std::size_t index) {
    m_items.remove(index);
    show_items();
    report_list();
}

void TileWindow::report_list() {
    if (!m_restored) {
        return;
    }
    // A list too long for one message is not kept; nor could it be sent in one.
    if (const std::wstring list = write_list(m_items.paths()); !list.empty()) {
        static_cast<void>(m_pipe.send(list)); // no host window: nobody to keep it
    }
}

void TileWindow::restore(const Restore& kept) {
    m_sendings.restore(kept.last_ticket, kept.sendings);
    take(kept.list);
    m_restored = true;
    report_list();
    if (kept.front) {
        bring_forward();
    }
}

void TileWindow::bring_forward() noexcept {
    if (IsIconic(handle()) != FALSE) {
        ShowWindow(handle(), SW_RESTORE);
    }
    SetForegroundWindow(handle());
}

void TileWindow::close() {
    const auto question =
        tile_close_prompt(m_sendings.active(), m_sendings.unsent(m_items.paths()));
    if (question && !ui::confirm(handle(), L"Send To PC", *question)) {
        return;
    }
    cancel();
    DestroyWindow(handle());
}

void TileWindow::send_list() {
    if (!m_sendings.from_list() && !m_items.items().empty()) {
        send(m_items.paths(), true);
    }
}

void TileWindow::send(const std::vector<std::filesystem::path>& paths, bool listed) {
    const std::uint32_t ticket = m_sendings.begin(paths, listed);
    if (!m_pipe.send(write_send(ticket, paths, listed))) {
        m_sendings.update({.ticket = ticket, .state = TileState::Failed});
    }
    show_items();
    show_progress();
}

void TileWindow::cancel() {
    for (const std::uint32_t ticket : m_sendings.tickets()) {
        if (!m_pipe.send(write_cancel(ticket))) {
            m_sendings.update({.ticket = ticket, .state = TileState::Failed});
        }
    }
    show_progress();
}

void TileWindow::hear() {
    if (const auto kept = m_pipe.take_restore()) {
        restore(*kept); // before the statuses, which came after it
    }
    bool news = false;
    for (const TileStatus& status : m_pipe.take()) {
        news = m_log.changes_with(status) || news;
        if (const auto saved = m_sendings.update(status); !saved.empty()) {
            m_items.remove(saved);
            report_list();
        }
    }
    if (m_pipe.take_front()) {
        bring_forward();
    }
    for (LogRows& log : m_pipe.take_rows()) {
        m_log.show(std::move(log));
    }
    if (news) {
        m_log.refresh();
    }
    show_items();
    show_progress();
}

void TileWindow::show_progress() noexcept {
    SetWindowTextW(m_status, m_sendings.line().c_str());
    EnableWindow(m_cancel, m_sendings.active() ? TRUE : FALSE);
    InvalidateRect(handle(), &m_bar, TRUE);
}

void TileWindow::show_items() noexcept {
    const bool empty = m_items.items().empty();
    m_list.refresh();
    ShowWindow(m_list.handle(), empty ? SW_HIDE : SW_SHOWNA);
    ShowWindow(m_hint, empty ? SW_SHOWNA : SW_HIDE);
    EnableWindow(m_send_button, empty || m_sendings.from_list() ? FALSE : TRUE);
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
        case WM_DRAWITEM:
            m_list.draw(*std::bit_cast<const DRAWITEMSTRUCT*>(lparam));
            return TRUE;
        case WM_VKEYTOITEM:
            if (LOWORD(wparam) == VK_DELETE) {
                remove(m_list.selected());
                return -2; // handled
            }
            return -1;
        case k_heard_message:
            hear();
            return 0;
        case k_measured_message:
            for (const auto& [path, size] : m_measurer.take()) {
                m_items.measured(path, size);
            }
            m_list.refresh();
            return 0;
        case WM_PAINT:
            paint();
            return 0;
        case WM_CLOSE:
            close();
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
        default:
            return std::nullopt;
    }
}

void TileWindow::command(int id) {
    if (id == k_log_id) {
        m_log.open(handle());
    } else if (id == k_add_files_id) {
        take(pick_items(handle(), Pick::Files));
    } else if (id == k_add_folder_id) {
        take(pick_items(handle(), Pick::Folders));
    } else if (id == k_send_id) {
        send_list();
    } else if (id == k_cancel_id) {
        cancel();
    } else if (id == k_at_once_id) {
        m_settings.send_dragged_at_once = SendMessageW(m_at_once, BM_GETCHECK, 0, 0) == BST_CHECKED;
        save_tile_settings(m_settings_file, m_settings);
    }
}

void TileWindow::paint() noexcept {
    const auto painting = wil::BeginPaint(handle());
    const wil::unique_hbrush accent{CreateSolidBrush(theme::accent())};
    if (m_sendings.active()) {
        const wil::unique_hbrush groove{CreateSolidBrush(theme::list_colours().back)};
        FillRect(painting.get(), &m_bar, groove.get());
        RECT filled = m_bar;
        filled.right =
            filled.left + static_cast<int>(m_sendings.fraction() * (m_bar.right - m_bar.left));
        FillRect(painting.get(), &filled, accent.get());
    }
    if (!m_hovering) {
        return;
    }
    RECT area{};
    GetClientRect(handle(), &area);
    for (int ring = 0; ring < scale(k_frame); ++ring) {
        FrameRect(painting.get(), &area, accent.get());
        InflateRect(&area, -1, -1);
    }
}

void TileWindow::lay_out() noexcept {
    if (m_status == nullptr) {
        return;
    }
    m_font = ui::create_font(dpi(), k_font_points);
    for (HWND control : {
             m_hint,
             m_add_files,
             m_add_folder,
             m_show_log,
             m_list.handle(),
             m_at_once,
             m_send_button,
             m_cancel,
             m_status,
         }) {
        ui::set_font(control, m_font.get());
    }
    m_list.set_dpi(dpi());
    RECT client{};
    GetClientRect(handle(), &client);
    const int margin = scale(k_margin);
    const int gap = scale(k_gap);
    const int button = scale(k_button_height);
    const int width = client.right - (2 * margin);
    const int half = (width - gap) / 2;
    const int third = (width - (2 * gap)) / 3;
    ui::move(m_add_files, margin, margin, third, button);
    ui::move(m_add_folder, margin + third + gap, margin, third, button);
    ui::move(m_show_log, margin + (2 * (third + gap)), margin, width - (2 * (third + gap)), button);
    const int top = margin + button + gap;
    const int buttons = client.bottom - margin - button;
    const int bar = buttons - gap - scale(k_bar_height);
    const int status = bar - (gap / 2) - scale(k_status_height);
    const int check = status - (gap / 2) - scale(k_check_height);
    m_bar = {.left = margin, .top = bar, .right = margin + width, .bottom = buttons - gap};
    ui::move(m_list.handle(), margin, top, width, check - gap - top);
    ui::move(m_hint, margin, top + (2 * gap), width, check - (3 * gap) - top);
    ui::move(m_at_once, margin, check, width, scale(k_check_height));
    ui::move(m_status, margin, status, width, scale(k_status_height));
    ui::move(m_send_button, margin, buttons, half, button);
    ui::move(m_cancel, margin + half + gap, buttons, width - half - gap, button);
    InvalidateRect(m_hint, nullptr, TRUE); // its text is centred: redraw it for the new width
    InvalidateRect(handle(), nullptr, TRUE);
}

} // namespace viewport::host::drop

#include "host/drop/log_window.hpp"

#include <windows.h>

#include <bit>
#include <cstddef>
#include <optional>
#include <utility>

#include "common/log.hpp"
#include "host/drop/tile_messages.hpp"
#include "ui/controls.hpp"
#include "ui/theme.hpp"

namespace viewport::host::drop {

namespace {

namespace theme = ui::theme;

constexpr int k_width = 600; ///< Device-independent pixels, as are the two below.
constexpr int k_height = 400;
constexpr int k_margin = 10;
constexpr int k_font_points = 9;
constexpr int k_list_id = 201;

} // namespace

void LogWindow::open(HWND beside) {
    if (handle() == nullptr) {
        constexpr DWORD k_style =
            WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
        if (auto made = create_window({
                .class_name = L"Viewport.SendLog",
                .title = L"Send To PC \u2014 Log",
                .style = k_style,
                .ex_style = 0,
                .width_dips = k_width,
                .height_dips = k_height,
                .resizable = true,
            });
            !made) {
            log::warning("the log window could not be made: {}", made.error().message());
            return;
        }
        m_list.create(handle(), k_list_id);
        lay_out();
        theme::attach(handle());
        RECT by{};
        RECT window{};
        GetWindowRect(beside, &by);
        GetWindowRect(handle(), &window);
        const int width = window.right - window.left;
        SetWindowPos(
            handle(),
            nullptr,
            by.right > width ? by.right - width : 0,
            by.top,
            0,
            0,
            SWP_NOSIZE | SWP_NOZORDER
        );
        m_list.refresh();
    }
    ShowWindow(handle(), SW_SHOWNORMAL);
    SetForegroundWindow(handle());
    refresh();
}

bool LogWindow::changes_with(const TileStatus& status) {
    const auto found = m_states.find(status.ticket);
    if (found != m_states.end() && found->second == status.state) {
        return false;
    }
    m_states.insert_or_assign(status.ticket, status.state);
    return true;
}

void LogWindow::refresh() {
    if (handle() != nullptr && IsWindowVisible(handle()) != FALSE) {
        ask({});
    }
}

void LogWindow::ask(LogKey folder) {
    if (!m_pipe.send(write_log_request(folder.sending, folder.node))) {
        log::warning("the log could not be asked for");
    }
}

void LogWindow::show(LogRows log) {
    if (log.folder.sending == 0) {
        m_tree.set_top(std::move(log.rows));
    } else {
        m_tree.set_children(log.folder, std::move(log.rows));
    }
    m_list.refresh();
}

void LogWindow::toggle(std::size_t index) {
    const std::optional<LogKey> wanted = m_tree.toggle(index);
    m_list.refresh();
    if (wanted) {
        ask(*wanted);
    }
}

std::optional<LRESULT> LogWindow::on_message(UINT message, WPARAM wparam, LPARAM lparam) {
    if (const auto themed = theme::on_message(handle(), message, wparam, lparam)) {
        return themed;
    }
    switch (message) {
        case WM_SIZE:
            lay_out();
            return 0;
        case WM_DRAWITEM:
            m_list.draw(*std::bit_cast<const DRAWITEMSTRUCT*>(lparam));
            return TRUE;
        case WM_VKEYTOITEM: {
            const std::size_t index = m_list.selected();
            const bool is_open = index < m_tree.shown().size() && m_tree.shown().at(index).open;
            if (LOWORD(wparam) == VK_RETURN || LOWORD(wparam) == VK_SPACE
                || (LOWORD(wparam) == VK_RIGHT && !is_open)
                || (LOWORD(wparam) == VK_LEFT && is_open)) {
                toggle(index);
                return -2; // handled
            }
            return -1;
        }
        case WM_CLOSE:
            ShowWindow(handle(), SW_HIDE); // it keeps which folders are open
            return 0;
        default:
            return std::nullopt;
    }
}

void LogWindow::lay_out() noexcept {
    if (m_list.handle() == nullptr) {
        return;
    }
    m_font = ui::create_font(dpi(), k_font_points);
    ui::set_font(m_list.handle(), m_font.get());
    m_list.set_dpi(dpi());
    RECT client{};
    GetClientRect(handle(), &client);
    const int margin = scale(k_margin);
    ui::move(
        m_list.handle(), margin, margin, client.right - (2 * margin), client.bottom - (2 * margin)
    );
    InvalidateRect(m_list.handle(), nullptr, TRUE);
}

} // namespace viewport::host::drop

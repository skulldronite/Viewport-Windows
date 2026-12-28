// The "Send To PC" window: a list of what is to be sent, filled by dragging or picking.

#pragma once

#include <windows.h>

#include <wil/resource.h>

#include <cstddef>
#include <filesystem>
#include <functional>
#include <optional>
#include <vector>

#include "common/error.hpp"
#include "host/drop/measurer.hpp"
#include "host/drop/tile_items.hpp"
#include "host/drop/tile_list.hpp"
#include "ui/window.hpp"

namespace viewport::host::drop {

class TileWindow : public ui::Window {
public:
    /// Sends the listed items to the host window.
    using Send = std::function<void(const std::vector<std::filesystem::path>&)>;

    explicit TileWindow(Send send)
        : m_send{std::move(send)}, m_list{m_items, [this](std::size_t index) { remove(index); }} {}

    /// Creates the window in the bottom right corner of the work area, without showing it.
    [[nodiscard]] Status create();

    /// Takes what was dragged onto the window, or picked.
    void take(const std::vector<std::filesystem::path>& paths);

    /// Shows or hides the frame that says a drop will be taken here.
    void set_hovering(bool hovering) noexcept;

protected:
    std::optional<LRESULT> on_message(UINT message, WPARAM wparam, LPARAM lparam) override;
    void on_scale_changed() override { lay_out(); }

private:
    void create_controls();
    void command(int id);
    void remove(std::size_t index);
    void send_list();
    /// Shows the list's state: its rows, or the hint if it is empty.
    void show_items() noexcept;
    void paint() noexcept;
    void lay_out() noexcept;

    Send m_send;
    ItemList m_items;
    TileList m_list;
    Measurer m_measurer;
    HWND m_hint = nullptr;
    HWND m_add_files = nullptr;
    HWND m_add_folder = nullptr;
    HWND m_send_button = nullptr;
    wil::unique_hfont m_font;
    bool m_hovering = false;
};

} // namespace viewport::host::drop

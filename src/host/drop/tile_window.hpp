// The "Send To PC" window: a list of what is to be sent, filled by dragging or picking.

#pragma once

#include <windows.h>

#include <wil/resource.h>

#include <cstddef>
#include <filesystem>
#include <optional>
#include <vector>

#include "common/error.hpp"
#include "host/drop/log_window.hpp"
#include "host/drop/measurer.hpp"
#include "host/drop/tile_items.hpp"
#include "host/drop/tile_list.hpp"
#include "host/drop/tile_pipe.hpp"
#include "host/drop/tile_progress.hpp"
#include "host/drop/tile_settings.hpp"
#include "ui/window.hpp"

namespace viewport::host::drop {

class TileWindow : public ui::Window {
public:
    /// Its settings are kept in `settings`.
    TileWindow(HostPipe& pipe, std::filesystem::path settings)
        : m_pipe{pipe},
          m_log{pipe},
          m_settings_file{std::move(settings)},
          m_list{m_items, [this](std::size_t index) { remove(index); }} {}

    /// Creates the window in the bottom right corner of the work area, without showing it.
    [[nodiscard]] Status create();

    /// What was dragged onto the window: sent at once if that is ticked, else listed.
    void dragged(const std::vector<std::filesystem::path>& paths);
    /// Puts items on the list.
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
    /// Sends these; `listed` says that they leave the list once saved.
    void send(const std::vector<std::filesystem::path>& paths, bool listed);
    void cancel();
    /// The title bar's X: asks first if something would stop or stay unsent.
    void close();
    /// Takes up the list and the sendings the host window kept.
    void restore(const Restore& kept);
    /// Has the host window keep the list as it is now.
    void report_list();
    void bring_forward() noexcept;
    /// Takes in what the host window said.
    void hear();
    void show_progress() noexcept;
    /// Shows the list's state: its rows, or the hint if it is empty.
    void show_items() noexcept;
    void paint() noexcept;
    void lay_out() noexcept;

    HostPipe& m_pipe;
    LogWindow m_log;
    std::filesystem::path m_settings_file;
    TileSettings m_settings;
    Sendings m_sendings;
    ItemList m_items;
    TileList m_list;
    Measurer m_measurer;
    HWND m_hint = nullptr;
    HWND m_add_files = nullptr;
    HWND m_add_folder = nullptr;
    HWND m_show_log = nullptr;
    HWND m_at_once = nullptr;
    HWND m_send_button = nullptr;
    HWND m_cancel = nullptr;
    HWND m_status = nullptr;
    RECT m_bar{}; ///< Where the progress bar is painted.
    wil::unique_hfont m_font;
    bool m_hovering = false;
    bool m_restored = false; ///< The list is not reported before what was kept has arrived.
};

} // namespace viewport::host::drop

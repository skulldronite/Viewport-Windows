// The "Log" window: what was sent while the host window has run, as a tree.

#pragma once

#include <windows.h>

#include <wil/resource.h>

#include <cstddef>
#include <map>
#include <optional>

#include "host/drop/host_messages.hpp"
#include "host/drop/log_list.hpp"
#include "host/drop/log_tree.hpp"
#include "host/drop/tile_pipe.hpp"
#include "ui/window.hpp"

namespace viewport::host::drop {

class LogWindow : public ui::Window {
public:
    explicit LogWindow(HostPipe& pipe)
        : m_pipe{pipe}, m_list{m_tree, [this](std::size_t index) { toggle(index); }} {}

    /// Shows the window, over `beside`, with the log as it is now.
    void open(HWND beside);
    /// Whether this news changes what the log says (not mere progress).
    [[nodiscard]] bool changes_with(const TileStatus& status);
    /// Asks for the log again, if the window is up.
    void refresh();
    /// Rows the host window sent.
    void show(LogRows log);

protected:
    std::optional<LRESULT> on_message(UINT message, WPARAM wparam, LPARAM lparam) override;
    void on_scale_changed() override { lay_out(); }

private:
    void toggle(std::size_t index);
    void ask(LogKey folder);
    void lay_out() noexcept;

    HostPipe& m_pipe;
    LogTree m_tree;
    LogList m_list;
    std::map<std::uint32_t, TileState> m_states; ///< By ticket, as last heard.
    wil::unique_hfont m_font;
};

} // namespace viewport::host::drop

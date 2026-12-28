// The "Send To PC" window.

#pragma once

#include <windows.h>

#include <wil/resource.h>

#include <filesystem>
#include <functional>
#include <optional>
#include <vector>

#include "common/error.hpp"
#include "ui/window.hpp"

namespace viewport::host::drop {

class TileWindow : public ui::Window {
public:
    /// Sends what was dropped or picked to the host window.
    using Send = std::function<void(const std::vector<std::filesystem::path>&)>;

    explicit TileWindow(Send send) : m_send{std::move(send)} {}

    /// Creates the window in the bottom right corner of the work area, without showing it.
    [[nodiscard]] Status create();

    /// Takes what was dragged onto the window.
    void take(const std::vector<std::filesystem::path>& paths);

    /// Shows or hides the frame that says a drop will be taken here.
    void set_hovering(bool hovering) noexcept;

protected:
    std::optional<LRESULT> on_message(UINT message, WPARAM wparam, LPARAM lparam) override;
    void on_scale_changed() override { lay_out(); }

private:
    void create_controls();
    void command(int id);
    void paint() noexcept;
    void lay_out() noexcept;

    Send m_send;
    HWND m_label = nullptr;
    HWND m_add_files = nullptr;
    HWND m_add_folder = nullptr;
    wil::unique_hfont m_font;
    bool m_hovering = false;
};

} // namespace viewport::host::drop

// The connect window's checkboxes and the clipboard list, each tied to a saved setting.

#pragma once

#include <windows.h>

#include <array>
#include <cstddef>

#include "client/settings.hpp"

namespace viewport::client {

class OptionBoxes {
public:
    static constexpr std::size_t k_count = 5;

    /// Creates the controls as children of `parent`, set as `settings` says. Their control ids
    /// are `first_id` to `first_id + k_count` (the last one is the clipboard list).
    void create(HWND parent, int first_id, const ClientSettings& settings);
    void set_font(HFONT font) const noexcept;
    /// One row each starting at `top`; all values in the window's physical pixels.
    void layout(int left, int width, int top, UINT dpi) const noexcept;
    /// The options that only apply when connecting are enabled when not in a session.
    void enable(bool idle) const noexcept;
    /// A box was clicked: writes its state into `settings`. False if `id` is not one of these.
    bool on_clicked(int id, ClientSettings& settings) const noexcept;
    /// Something was chosen in a list: false if it was not the clipboard list's choice.
    bool on_clipboard_chosen(int id, int code, ClientSettings& settings) const noexcept;

private:
    std::array<HWND, k_count> m_boxes{};
    HWND m_clipboard_label = nullptr;
    HWND m_clipboard = nullptr;
    int m_first_id = 0;
};

} // namespace viewport::client

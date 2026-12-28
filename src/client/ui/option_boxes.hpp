// The connect window's checkboxes and the clipboard list, each tied to a saved setting.

#pragma once

#include <windows.h>

#include <array>
#include <cstddef>

#include "client/settings.hpp"
#include "client/ui/quality_options.hpp"

namespace viewport::client {

class OptionBoxes {
public:
    static constexpr std::size_t k_count = 6;

    /// Creates the controls as children of `parent`, set as `settings` says. Their control ids
    /// are `first_id` to `first_id + k_count + 1` (the last two are the clipboard list and the
    /// box under it).
    void create(HWND parent, int first_id, const ClientSettings& settings);
    void set_font(HFONT font) const noexcept;
    /// The picture's boxes in rows from `picture_top`; the sound, the clipboard list with what
    /// belongs to it, and the rest from `sound_top`.
    void layout(const Columns& columns, int picture_top, int sound_top, UINT dpi) const noexcept;
    /// The options that only apply when connecting are enabled when not in a session; sending
    /// copies at once also needs the whole clipboard to be shared.
    void enable(bool idle, protocol::ClipboardMode clipboard) const noexcept;
    /// A box was clicked: writes its state into `settings`. False if `id` is not one of these.
    bool on_clicked(int id, ClientSettings& settings) const noexcept;
    /// Something was chosen in a list: false if it was not the clipboard list's choice.
    bool on_clipboard_chosen(int id, int code, ClientSettings& settings) const noexcept;

private:
    std::array<HWND, k_count> m_boxes{};
    HWND m_clipboard_label = nullptr;
    HWND m_clipboard = nullptr;
    HWND m_at_once = nullptr;
    HWND m_at_once_note = nullptr;
    int m_first_id = 0;
};

} // namespace viewport::client

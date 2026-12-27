// The connect window's picture size and bitrate lists and its encoder slider (1 = fastest, 7 =
// best picture).

#pragma once

#include <windows.h>

#include "client/stream_quality.hpp"

namespace viewport::client {

class QualityOptions {
public:
    /// Creates the labels, lists and slider as children of `parent`, showing `quality`.
    void create(HWND parent, const StreamQuality& quality);
    void set_font(HFONT font) const noexcept;
    /// Three rows starting at `top`; all values in the window's physical pixels.
    void layout(int label_left, int field_left, int field_width, int top, UINT dpi) const noexcept;
    /// What the lists and the slider show now.
    [[nodiscard]] StreamQuality selected() const noexcept;
    void enable(bool enabled) const noexcept;
    /// The slider moved (the parent got WM_HSCROLL): shows its new number.
    void on_scroll() const noexcept;

private:
    HWND m_size_label = nullptr;
    HWND m_size = nullptr;
    HWND m_bitrate_label = nullptr;
    HWND m_bitrate = nullptr;
    HWND m_effort_label = nullptr;
    HWND m_effort = nullptr;
    HWND m_effort_value = nullptr;
};

} // namespace viewport::client

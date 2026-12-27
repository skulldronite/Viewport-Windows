// The connect window's two drop-down lists: picture size and bitrate.

#pragma once

#include <windows.h>

#include "client/stream_quality.hpp"

namespace viewport::client {

class QualityOptions {
public:
    /// Creates the labels and lists as children of `parent`, showing `quality`.
    void create(HWND parent, const StreamQuality& quality);
    void set_font(HFONT font) const noexcept;
    /// Two rows starting at `top`; all values in the window's physical pixels.
    void layout(int label_left, int field_left, int field_width, int top, UINT dpi) const noexcept;
    /// What the lists show now.
    [[nodiscard]] StreamQuality selected() const noexcept;
    void enable(bool enabled) const noexcept;

private:
    HWND m_size_label = nullptr;
    HWND m_size = nullptr;
    HWND m_bitrate_label = nullptr;
    HWND m_bitrate = nullptr;
};

} // namespace viewport::client

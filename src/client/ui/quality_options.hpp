// The connect window's picture size, bitrate and video format lists and its encoder slider (1 =
// fastest, 7 = best picture).

#pragma once

#include <windows.h>

#include "client/stream_quality.hpp"

namespace viewport::client {

/// Where a row's label and field go, in the window's physical pixels.
struct Columns {
    int label_left = 0;
    int field_left = 0;
    int field_width = 0;
};

class QualityOptions {
public:
    /// Creates the labels, lists and slider as children of `parent`, showing `quality`. Without
    /// `views_hevc` (this computer cannot properly show H.265) the format list is greyed out.
    void create(HWND parent, const StreamQuality& quality, bool views_hevc);
    void set_font(HFONT font) const noexcept;
    /// The picture size in one row at `picture_top`; video format, bitrate and quality in
    /// three rows from `video_top`.
    void layout(const Columns& columns, int picture_top, int video_top, UINT dpi) const noexcept;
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
    HWND m_format_label = nullptr;
    HWND m_format = nullptr;
    bool m_views_hevc = false;
    bool m_h264_only = false; ///< The saved choice.
};

} // namespace viewport::client

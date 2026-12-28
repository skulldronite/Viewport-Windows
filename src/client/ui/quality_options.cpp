#include "client/ui/quality_options.hpp"

#include <windows.h>

#include <commctrl.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <format>
#include <string>
#include <utility>

#include "client/stream_quality.hpp"
#include "protocol/constants.hpp"
#include "ui/controls.hpp"

namespace viewport::client {

namespace {

/// The picture sizes in the order listed.
constexpr std::array k_sizes{
    PictureSize::MatchScreen,
    PictureSize::Full,
    PictureSize::Up1080p,
    PictureSize::Up720p,
};
constexpr std::array<const wchar_t*, k_sizes.size()> k_size_texts{
    L"Match this screen",
    L"PC's full resolution",
    L"Up to 1080p",
    L"Up to 720p",
};

/// The selected position, or 0 if nothing is selected.
[[nodiscard]] std::size_t selection(HWND list, std::size_t count) noexcept {
    const LRESULT index = SendMessageW(list, CB_GETCURSEL, 0, 0);
    return index < 0 || std::cmp_greater_equal(index, count) ? 0 : static_cast<std::size_t>(index);
}

template <typename Range, typename Value>
void select(HWND list, const Range& values, const Value& value) noexcept {
    const auto found = std::ranges::find(values, value);
    const auto index = found == values.end() ? 0 : std::ranges::distance(values.begin(), found);
    SendMessageW(list, CB_SETCURSEL, static_cast<WPARAM>(index), 0);
}

[[nodiscard]] std::uint8_t position(HWND slider) noexcept {
    return static_cast<std::uint8_t>(SendMessageW(slider, TBM_GETPOS, 0, 0));
}

} // namespace

void QualityOptions::create(HWND parent, const StreamQuality& quality, bool views_hevc) {
    m_views_hevc = views_hevc;
    m_h264_only = quality.h264_only;
    constexpr DWORD k_list_style = CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP;
    m_size_label = ui::create_control(parent, L"STATIC", "Picture size", SS_LEFT, 0);
    m_size = ui::create_control(parent, L"COMBOBOX", "", k_list_style, 0);
    m_bitrate_label = ui::create_control(parent, L"STATIC", "Bitrate", SS_LEFT, 0);
    m_bitrate = ui::create_control(parent, L"COMBOBOX", "", k_list_style, 0);

    m_format_label = ui::create_control(parent, L"STATIC", "Video format", SS_LEFT, 0);
    m_format = ui::create_control(parent, L"COMBOBOX", "", k_list_style, 0);
    ui::add_list_item(m_format, L"Automatic");
    ui::add_list_item(m_format, L"H.264");
    // A computer that cannot show H.265 gets H.264 whatever was chosen elsewhere.
    SendMessageW(m_format, CB_SETCURSEL, quality.h264_only || !views_hevc ? 1 : 0, 0);
    EnableWindow(m_format, views_hevc ? TRUE : FALSE);

    for (const wchar_t* const text : k_size_texts) {
        ui::add_list_item(m_size, text);
    }
    for (const auto mbps : k_bitrate_choices_mbps) {
        ui::add_list_item(
            m_bitrate, mbps == 0 ? std::wstring{L"Automatic"} : std::format(L"{} Mbps", mbps)
        );
    }
    select(m_size, k_sizes, quality.picture_size);
    select(m_bitrate, k_bitrate_choices_mbps, quality.bitrate_mbps);

    const INITCOMMONCONTROLSEX classes{.dwSize = sizeof(classes), .dwICC = ICC_BAR_CLASSES};
    InitCommonControlsEx(&classes);
    m_effort_label = ui::create_control(parent, L"STATIC", "Quality", SS_LEFT, 0);
    m_effort = ui::create_control(parent, TRACKBAR_CLASSW, "", TBS_AUTOTICKS | WS_TABSTOP, 0);
    m_effort_value = ui::create_control(parent, L"STATIC", "", SS_RIGHT, 0);
    SendMessageW(
        m_effort,
        TBM_SETRANGE,
        FALSE,
        MAKELPARAM(protocol::k_min_encoder_effort, protocol::k_max_encoder_effort)
    );
    SendMessageW(m_effort, TBM_SETPOS, TRUE, quality.encoder_effort);
    on_scroll();
}

void QualityOptions::on_scroll() const noexcept {
    // One digit, written in place: nothing here may throw.
    constexpr int k_largest_digit = 9;
    static_assert(protocol::k_max_encoder_effort <= k_largest_digit);
    const std::array<wchar_t, 2> text{static_cast<wchar_t>(L'0' + position(m_effort)), L'\0'};
    SetWindowTextW(m_effort_value, text.data());
}

void QualityOptions::set_font(HFONT font) const noexcept {
    for (HWND control : {
             m_size_label,
             m_size,
             m_bitrate_label,
             m_bitrate,
             m_effort_label,
             m_effort,
             m_effort_value,
             m_format_label,
             m_format,
         }) {
        ui::set_font(control, font);
    }
}

// Layout coordinates in DIPs; naming each would add noise without meaning.
// NOLINTBEGIN(readability-magic-numbers)
void QualityOptions::layout(
    const Columns& columns, int picture_top, int video_top, UINT dpi
) const noexcept {
    const auto scale = [dpi](int dips) {
        return MulDiv(dips, static_cast<int>(dpi), USER_DEFAULT_SCREEN_DPI);
    };
    // A drop-down list's height includes the list it opens.
    const int open_height = scale(220);
    const int label_width = columns.field_left - columns.label_left;
    const auto row = [&](HWND label, HWND field, int top) {
        ui::move(label, columns.label_left, top + scale(4), label_width, scale(22));
        ui::move(field, columns.field_left, top, columns.field_width, open_height);
    };
    row(m_size_label, m_size, picture_top);
    row(m_format_label, m_format, video_top);
    row(m_bitrate_label, m_bitrate, video_top + scale(34));
    const int value_width = scale(24);
    const int slider_top = video_top + scale(68);
    ui::move(m_effort_label, columns.label_left, slider_top + scale(4), label_width, scale(22));
    ui::move(
        m_effort, columns.field_left, slider_top, columns.field_width - value_width, scale(30)
    );
    ui::move(
        m_effort_value,
        columns.field_left + columns.field_width - value_width,
        slider_top + scale(4),
        value_width,
        scale(22)
    );
}
// NOLINTEND(readability-magic-numbers)

StreamQuality QualityOptions::selected() const noexcept {
    return StreamQuality{
        .picture_size = k_sizes.at(selection(m_size, k_sizes.size())),
        .bitrate_mbps =
            k_bitrate_choices_mbps.at(selection(m_bitrate, k_bitrate_choices_mbps.size())),
        .encoder_effort = position(m_effort),
        // The greyed list does not show the user's own choice, which is kept.
        .h264_only = m_views_hevc ? selection(m_format, 2) == 1 : m_h264_only,
    };
}

void QualityOptions::enable(bool enabled) const noexcept {
    EnableWindow(m_size, enabled ? TRUE : FALSE);
    EnableWindow(m_bitrate, enabled ? TRUE : FALSE);
    EnableWindow(m_effort, enabled ? TRUE : FALSE);
    EnableWindow(m_format, enabled && m_views_hevc ? TRUE : FALSE);
}

} // namespace viewport::client

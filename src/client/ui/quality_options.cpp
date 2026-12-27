#include "client/ui/quality_options.hpp"

#include <windows.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <format>
#include <string>
#include <utility>

#include "client/stream_quality.hpp"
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

void add_item(HWND list, const wchar_t* text) noexcept {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    SendMessageW(list, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(text));
}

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

} // namespace

void QualityOptions::create(HWND parent, const StreamQuality& quality) {
    constexpr DWORD k_list_style = CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP;
    m_size_label = ui::create_control(parent, L"STATIC", "Picture size", SS_LEFT, 0);
    m_size = ui::create_control(parent, L"COMBOBOX", "", k_list_style, 0);
    m_bitrate_label = ui::create_control(parent, L"STATIC", "Bitrate", SS_LEFT, 0);
    m_bitrate = ui::create_control(parent, L"COMBOBOX", "", k_list_style, 0);

    for (const wchar_t* const text : k_size_texts) {
        add_item(m_size, text);
    }
    for (const auto mbps : k_bitrate_choices_mbps) {
        add_item(m_bitrate, mbps == 0 ? L"Automatic" : std::format(L"{} Mbps", mbps).c_str());
    }
    select(m_size, k_sizes, quality.picture_size);
    select(m_bitrate, k_bitrate_choices_mbps, quality.bitrate_mbps);
}

void QualityOptions::set_font(HFONT font) const noexcept {
    for (HWND control : {m_size_label, m_size, m_bitrate_label, m_bitrate}) {
        ui::set_font(control, font);
    }
}

// Layout coordinates in DIPs; naming each would add noise without meaning.
// NOLINTBEGIN(readability-magic-numbers)
void QualityOptions::layout(
    int label_left, int field_left, int field_width, int top, UINT dpi
) const noexcept {
    const auto scale = [dpi](int dips) {
        return MulDiv(dips, static_cast<int>(dpi), USER_DEFAULT_SCREEN_DPI);
    };
    // A drop-down list's height includes the list it opens.
    const int open_height = scale(220);
    const int label_width = field_left - label_left;
    ui::move(m_size_label, label_left, top + scale(4), label_width, scale(22));
    ui::move(m_size, field_left, top, field_width, open_height);
    ui::move(m_bitrate_label, label_left, top + scale(40), label_width, scale(22));
    ui::move(m_bitrate, field_left, top + scale(36), field_width, open_height);
}
// NOLINTEND(readability-magic-numbers)

StreamQuality QualityOptions::selected() const noexcept {
    return StreamQuality{
        .picture_size = k_sizes.at(selection(m_size, k_sizes.size())),
        .bitrate_mbps =
            k_bitrate_choices_mbps.at(selection(m_bitrate, k_bitrate_choices_mbps.size())),
    };
}

void QualityOptions::enable(bool enabled) const noexcept {
    EnableWindow(m_size, enabled ? TRUE : FALSE);
    EnableWindow(m_bitrate, enabled ? TRUE : FALSE);
}

} // namespace viewport::client

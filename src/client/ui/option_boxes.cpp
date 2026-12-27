#include "client/ui/option_boxes.hpp"

#include <windows.h>

#include <array>
#include <cstddef>

#include "client/settings.hpp"
#include "ui/controls.hpp"

namespace viewport::client {

namespace {

struct Box {
    const char* text;
    bool& (*value)(ClientSettings&) noexcept;
    bool only_when_idle; ///< Takes effect when connecting.
};

constexpr std::array k_boxes{
    Box{
        .text = "Play the PC's sound on this laptop",
        .value = [](ClientSettings& s) noexcept -> bool& { return s.audio; },
        .only_when_idle = true,
    },
    Box{
        .text = "Share the clipboard",
        .value = [](ClientSettings& s) noexcept -> bool& { return s.clipboard; },
        .only_when_idle = true,
    },
    Box{
        .text = "Keep this laptop awake while streaming",
        .value = [](ClientSettings& s) noexcept -> bool& { return s.keep_awake; },
        .only_when_idle = false,
    },
    Box{
        .text = "Never stretch a smaller PC screen",
        .value = [](ClientSettings& s) noexcept -> bool& { return s.never_enlarge; },
        .only_when_idle = false,
    },
    Box{
        .text = "Match the PC's screen to this one",
        .value = [](ClientSettings& s) noexcept -> bool& { return s.quality.match_display; },
        .only_when_idle = true,
    },
    Box{
        .text = "Full colour (sharper coloured text)",
        .value = [](ClientSettings& s) noexcept -> bool& { return s.quality.full_colour; },
        .only_when_idle = true,
    },
};
static_assert(k_boxes.size() == OptionBoxes::k_count);

// Sizes in device-independent pixels.
constexpr int k_row_height = 24;
constexpr int k_row_step = 28;

} // namespace

void OptionBoxes::create(HWND parent, int first_id, const ClientSettings& settings) {
    m_first_id = first_id;
    ClientSettings values = settings;
    for (std::size_t index = 0; index < k_count; ++index) {
        const Box& box = k_boxes.at(index);
        HWND control = ui::create_control(
            parent,
            L"BUTTON",
            box.text,
            BS_AUTOCHECKBOX | WS_TABSTOP,
            first_id + static_cast<int>(index)
        );
        SendMessageW(control, BM_SETCHECK, box.value(values) ? BST_CHECKED : BST_UNCHECKED, 0);
        m_boxes.at(index) = control;
    }
}

void OptionBoxes::set_font(HFONT font) const noexcept {
    for (HWND control : m_boxes) {
        ui::set_font(control, font);
    }
}

void OptionBoxes::layout(int left, int width, int top, UINT dpi) const noexcept {
    const auto scale = [dpi](int dips) {
        return MulDiv(dips, static_cast<int>(dpi), USER_DEFAULT_SCREEN_DPI);
    };
    int row = 0;
    for (HWND control : m_boxes) {
        ui::move(control, left, top + scale(row * k_row_step), width, scale(k_row_height));
        ++row;
    }
}

void OptionBoxes::enable(bool idle) const noexcept {
    auto box = k_boxes.begin();
    for (HWND control : m_boxes) {
        EnableWindow(control, idle || !box->only_when_idle ? TRUE : FALSE);
        ++box;
    }
}

bool OptionBoxes::on_clicked(int id, ClientSettings& settings) const noexcept {
    auto box = k_boxes.begin();
    int box_id = m_first_id;
    for (HWND control : m_boxes) {
        if (box_id == id) {
            box->value(settings) = SendMessageW(control, BM_GETCHECK, 0, 0) == BST_CHECKED;
            return true;
        }
        ++box;
        ++box_id;
    }
    return false;
}

} // namespace viewport::client

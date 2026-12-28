#include "client/ui/option_boxes.hpp"

#include <windows.h>

#include <array>
#include <cstddef>
#include <utility>

#include "client/settings.hpp"
#include "ui/controls.hpp"
#include "ui/theme.hpp"

namespace viewport::client {

namespace {

struct Box {
    const char* text;
    bool& (*value)(ClientSettings&) noexcept;
    bool only_when_idle; ///< Takes effect when connecting.
};

/// The picture's boxes first, then the sound and sharing ones.
constexpr std::array k_boxes{
    Box{
        .text = "Match the PC's screen to this one",
        .value = [](ClientSettings& s) noexcept -> bool& { return s.quality.match_display; },
        .only_when_idle = true,
    },
    Box{
        .text = "Never stretch a smaller PC screen",
        .value = [](ClientSettings& s) noexcept -> bool& { return s.never_enlarge; },
        .only_when_idle = false,
    },
    Box{
        .text = "Full colour (sharper coloured text)",
        .value = [](ClientSettings& s) noexcept -> bool& { return s.quality.full_colour; },
        .only_when_idle = true,
    },
    Box{
        .text = "Play the PC's sound on this PC",
        .value = [](ClientSettings& s) noexcept -> bool& { return s.audio; },
        .only_when_idle = true,
    },
    Box{
        .text = "Give \"Send To PC\" its own taskbar icon",
        .value = [](ClientSettings& s) noexcept -> bool& { return s.separate_tile_icon; },
        .only_when_idle = true,
    },
    Box{
        .text = "Keep this PC awake while streaming",
        .value = [](ClientSettings& s) noexcept -> bool& { return s.keep_awake; },
        .only_when_idle = false,
    },
};
static_assert(k_boxes.size() == OptionBoxes::k_count);

// Sizes in device-independent pixels.
constexpr int k_row_height = 24;
constexpr int k_row_step = 26;
/// The combo box's height with its list open.
constexpr int k_drop_height = 110;
/// How many of the boxes are about the picture.
constexpr int k_picture_boxes = 3;
/// Rows below the sound and sharing heading: the sound, the clipboard list, the box under it
/// with its note, then the rest.
constexpr int k_clipboard_top = k_row_step;
constexpr int k_at_once_top = k_clipboard_top + 32;
constexpr int k_note_top = k_at_once_top + 24;
constexpr int k_after_clipboard = k_note_top + 22;
constexpr int k_note_height = 18;
/// The note lines up with its box's text.
/// Where a checkbox's text begins, so the note lines up with it.
constexpr int k_note_indent = 20;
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
    m_clipboard_label = ui::create_control(parent, L"STATIC", "Share the clipboard", SS_LEFT, 0);
    m_clipboard = ui::create_control(
        parent, L"COMBOBOX", "", CBS_DROPDOWNLIST | WS_TABSTOP, first_id + static_cast<int>(k_count)
    );
    // In the order of protocol::ClipboardMode.
    for (const wchar_t* mode : {L"Off", L"Text and images", L"Everything"}) {
        ui::add_list_item(m_clipboard, mode);
    }
    SendMessageW(m_clipboard, CB_SETCURSEL, std::to_underlying(settings.clipboard), 0);
    m_at_once = ui::create_control(
        parent,
        L"BUTTON",
        "Send copied files right away",
        BS_AUTOCHECKBOX | WS_TABSTOP,
        first_id + static_cast<int>(k_count) + 1
    );
    SendMessageW(
        m_at_once, BM_SETCHECK, values.send_copies_at_once ? BST_CHECKED : BST_UNCHECKED, 0
    );
    m_at_once_note = ui::create_control(
        parent, L"STATIC", "Large files use your network as soon as you copy them.", SS_LEFT, 0
    );
    ui::theme::set_muted(m_at_once_note); // never disabled: dark mode would emboss it
}

void OptionBoxes::set_font(HFONT font) const noexcept {
    for (HWND control : m_boxes) {
        ui::set_font(control, font);
    }
    ui::set_font(m_clipboard_label, font);
    ui::set_font(m_clipboard, font);
    ui::set_font(m_at_once, font);
    ui::set_font(m_at_once_note, font);
}

void OptionBoxes::layout(
    const Columns& columns, int picture_top, int sound_top, UINT dpi
) const noexcept {
    const auto scale = [dpi](int dips) {
        return MulDiv(dips, static_cast<int>(dpi), USER_DEFAULT_SCREEN_DPI);
    };
    const int width = columns.field_left + columns.field_width - columns.label_left;
    const auto place = [&](HWND box, int top) {
        ui::move(box, columns.label_left, top, width, scale(k_row_height));
    };
    int row = 0;
    for (HWND control : m_boxes) {
        if (row < k_picture_boxes) {
            place(control, picture_top + scale(row * k_row_step));
        } else if (row == k_picture_boxes) {
            place(control, sound_top);
        } else {
            const int after = row - k_picture_boxes - 1;
            place(control, sound_top + scale(k_after_clipboard + (after * k_row_step)));
        }
        ++row;
    }
    const int line = sound_top + scale(k_clipboard_top);
    ui::move(
        m_clipboard_label,
        columns.label_left,
        line + scale(4),
        columns.field_left - columns.label_left,
        scale(k_row_height)
    );
    ui::move(m_clipboard, columns.field_left, line, columns.field_width, scale(k_drop_height));
    place(m_at_once, sound_top + scale(k_at_once_top));
    ui::move(
        m_at_once_note,
        columns.label_left + scale(k_note_indent),
        sound_top + scale(k_note_top),
        width - scale(k_note_indent),
        scale(k_note_height)
    );
}
void OptionBoxes::enable(bool idle, protocol::ClipboardMode clipboard) const noexcept {
    auto box = k_boxes.begin();
    for (HWND control : m_boxes) {
        EnableWindow(control, idle || !box->only_when_idle ? TRUE : FALSE);
        ++box;
    }
    EnableWindow(m_clipboard, idle ? TRUE : FALSE);
    const bool files = idle && clipboard == protocol::ClipboardMode::Everything;
    EnableWindow(m_at_once, files ? TRUE : FALSE);
}

bool OptionBoxes::on_clipboard_chosen(int id, int code, ClientSettings& settings) const noexcept {
    if (id != m_first_id + static_cast<int>(k_count) || code != CBN_SELCHANGE) {
        return false;
    }
    const LRESULT chosen = SendMessageW(m_clipboard, CB_GETCURSEL, 0, 0);
    if (std::cmp_equal(chosen, std::to_underlying(protocol::ClipboardMode::Off))) {
        settings.clipboard = protocol::ClipboardMode::Off;
    } else if (std::cmp_equal(chosen, std::to_underlying(protocol::ClipboardMode::Everything))) {
        settings.clipboard = protocol::ClipboardMode::Everything;
    } else {
        settings.clipboard = protocol::ClipboardMode::TextAndImages;
    }
    return true;
}

bool OptionBoxes::on_clicked(int id, ClientSettings& settings) const noexcept {
    if (id == m_first_id + static_cast<int>(k_count) + 1) {
        settings.send_copies_at_once = SendMessageW(m_at_once, BM_GETCHECK, 0, 0) == BST_CHECKED;
        return true;
    }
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

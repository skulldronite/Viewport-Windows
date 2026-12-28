#include "client/ui/address_picker.hpp"

#include <windows.h>

#include <algorithm>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include "client/saved_pcs.hpp"
#include "common/text.hpp"
#include "ui/controls.hpp"

namespace viewport::client {

namespace {

constexpr WPARAM k_max_text_length = 100;

// Sizes in device-independent pixels.
constexpr int k_label_height = 22;
constexpr int k_label_drop = 4;
constexpr int k_button_width = 70;
constexpr int k_gap = 8;
/// A drop-down list's height includes the list it opens.
constexpr int k_open_height = 220;

} // namespace

void AddressPicker::create(HWND parent, int list_id, int remove_id) {
    m_list_id = list_id;
    m_remove_id = remove_id;
    m_label = ui::create_control(parent, L"STATIC", "PC address", SS_LEFT, 0);
    m_list = ui::create_control(
        parent, L"COMBOBOX", "", CBS_DROPDOWN | CBS_AUTOHSCROLL | WS_VSCROLL | WS_TABSTOP, list_id
    );
    m_remove = ui::create_control(parent, L"BUTTON", "Remove", WS_TABSTOP, remove_id);
    SendMessageW(m_list, CB_LIMITTEXT, k_max_text_length, 0);
}

void AddressPicker::show(const std::vector<SavedPc>& pcs) {
    SendMessageW(m_list, CB_RESETCONTENT, 0, 0);
    m_saved.clear();
    for (const SavedPc& pc : pcs) {
        const std::wstring label =
            to_wide(pc_label(pc)).value_or(to_wide(pc.address).value_or(L""));
        ui::add_list_item(m_list, label);
        m_saved.push_back(pc.address);
    }
    if (pcs.empty()) {
        SetWindowTextW(m_list, L"");
    } else {
        SendMessageW(m_list, CB_SETCURSEL, 0, 0);
    }
    update_remove(pcs.empty() ? std::string{} : pcs.front().address);
    show_from_start();
}

void AddressPicker::show_from_start() const noexcept {
    SendMessageW(m_list, CB_SETEDITSEL, 0, MAKELPARAM(0, 0));
}

void AddressPicker::set_font(HFONT font) const noexcept {
    for (HWND control : {m_label, m_list, m_remove}) {
        ui::set_font(control, font);
    }
}

void AddressPicker::layout(
    int label_left, int field_left, int field_width, int top, UINT dpi
) const noexcept {
    const auto scale = [dpi](int dips) {
        return MulDiv(dips, static_cast<int>(dpi), USER_DEFAULT_SCREEN_DPI);
    };
    const int button_width = scale(k_button_width);
    const int list_width = field_width - button_width - scale(k_gap);
    const int label_top = top + scale(k_label_drop);
    ui::move(m_label, label_left, label_top, field_left - label_left, scale(k_label_height));
    ui::move(m_list, field_left, top + 1, list_width, scale(k_open_height));
    const int button_left = field_left + field_width - button_width;
    // As tall as the drop-down's field, which follows the font.
    RECT field{};
    GetWindowRect(m_list, &field);
    ui::move(m_remove, button_left, top + 1, button_width, field.bottom - field.top);
    show_from_start(); // a drop-down selects all of its text when it is sized
}

void AddressPicker::enable(bool enabled) {
    m_enabled = enabled;
    EnableWindow(m_list, enabled ? TRUE : FALSE);
    update_remove(address());
}

void AddressPicker::focus() const noexcept {
    SetFocus(m_list);
}

std::string AddressPicker::address() const {
    const std::string text = ui::get_text(m_list);
    return std::string{address_in(text)};
}

bool AddressPicker::on_command(int id, int code, std::vector<SavedPc>& pcs) {
    if (id == m_list_id && code == CBN_EDITCHANGE) {
        update_remove(address());
    } else if (id == m_list_id && code == CBN_SELCHANGE) {
        // The field does not show the picked entry yet, so ask the list which one it is.
        const LRESULT index = SendMessageW(m_list, CB_GETCURSEL, 0, 0);
        if (index >= 0 && std::cmp_less(index, m_saved.size())) {
            update_remove(m_saved.at(static_cast<std::size_t>(index)));
        }
    } else if (id == m_remove_id && code == BN_CLICKED && forget_pc(pcs, address())) {
        show(pcs);
        focus();
        return true;
    }
    return false;
}

void AddressPicker::update_remove(const std::string& shown) const {
    const bool saved = std::ranges::find(m_saved, shown) != m_saved.end();
    EnableWindow(m_remove, m_enabled && saved ? TRUE : FALSE);
}

} // namespace viewport::client

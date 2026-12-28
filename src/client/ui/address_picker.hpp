// The connect window's "PC address" row: an editable drop-down of the saved PCs, the last used
// one preselected, and a button that removes the entry shown. Typing any address still works.

#pragma once

#include <windows.h>

#include <string>
#include <vector>

#include "client/saved_pcs.hpp"

namespace viewport::client {

class AddressPicker {
public:
    /// Creates the label, the drop-down and the Remove button as children of `parent`.
    void create(HWND parent, int list_id, int remove_id);
    /// Lists `pcs` and shows the first of them (nothing if there is none).
    void show(const std::vector<SavedPc>& pcs);
    void set_font(HFONT font) const noexcept;
    /// One row starting at `top`; all values in the window's physical pixels.
    void layout(int label_left, int field_left, int field_width, int top, UINT dpi) const noexcept;
    void enable(bool enabled);
    void focus() const noexcept;
    /// The address typed or picked (not yet checked).
    [[nodiscard]] std::string address() const;
    /// A WM_COMMAND for one of these controls. True if it removed an entry from `pcs`.
    bool on_command(int id, int code, std::vector<SavedPc>& pcs);

    /// Nothing selected, so a name too long for the field is cut at its end, not its start.
    void show_from_start() const noexcept;

private:
    /// The Remove button works while the address shown is a saved one.
    void update_remove(const std::string& shown) const;

    HWND m_label = nullptr;
    HWND m_list = nullptr;
    HWND m_remove = nullptr;
    int m_list_id = 0;
    int m_remove_id = 0;
    bool m_enabled = true;
    std::vector<std::string> m_saved; ///< The listed addresses, in the list's order.
};

} // namespace viewport::client

// The list of the log window: one owner-drawn row for each item, indented in its folder, with an
// arrow on the left of a folder.

#pragma once

#include <windows.h>

#include <cstddef>
#include <functional>
#include <string>

#include "host/drop/log_tree.hpp"

namespace viewport::host::drop {

/// "14:05", in the user's own way of writing it.
[[nodiscard]] std::wstring time_of(std::uint64_t filetime);

class LogList {
public:
    /// Told the row of a folder that is to open or close.
    using Toggle = std::function<void(std::size_t index)>;

    LogList(const LogTree& tree, Toggle toggle) : m_tree{&tree}, m_toggle{std::move(toggle)} {}

    void create(HWND parent, int id);
    void set_dpi(UINT dpi) noexcept;
    /// Takes in the tree's rows.
    void refresh() noexcept;
    /// The selected row; past the last if none is.
    [[nodiscard]] std::size_t selected() const noexcept;
    void draw(const DRAWITEMSTRUCT& item) const;
    [[nodiscard]] HWND handle() const noexcept { return m_list; }

private:
    [[nodiscard]] int scaled(int dips) const noexcept;
    void clicked(POINT at) const;
    static LRESULT CALLBACK
    procedure(HWND list, UINT message, WPARAM wparam, LPARAM lparam, UINT_PTR id, DWORD_PTR self);

    const LogTree* m_tree;
    Toggle m_toggle;
    HWND m_list = nullptr;
    UINT m_dpi = USER_DEFAULT_SCREEN_DPI;
};

} // namespace viewport::host::drop

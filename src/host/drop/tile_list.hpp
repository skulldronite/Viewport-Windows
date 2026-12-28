// The list box of the "Send To PC" window: one row per item, with its size and an x that takes
// it off the list (never off the disk). Rows are drawn here; the items stay in the ItemList.

#pragma once

#include <windows.h>

#include <commctrl.h>

#include <cstddef>
#include <functional>

#include "host/drop/tile_items.hpp"

namespace viewport::host::drop {

class TileList {
public:
    using Remove = std::function<void(std::size_t index)>;

    TileList(const ItemList& items, Remove remove) : m_items{items}, m_remove{std::move(remove)} {}
    TileList(const TileList&) = delete;
    TileList& operator=(const TileList&) = delete;
    TileList(TileList&&) = delete;
    TileList& operator=(TileList&&) = delete;
    ~TileList() = default;

    void create(HWND parent, int id);
    [[nodiscard]] HWND handle() const noexcept { return m_list; }
    /// Call after the items changed.
    void refresh() noexcept;
    void set_dpi(UINT dpi) noexcept;
    /// WM_DRAWITEM of the parent.
    void draw(const DRAWITEMSTRUCT& item) const;
    /// The index of the selected row, or one past the items if none is.
    [[nodiscard]] std::size_t selected() const noexcept;

private:
    static LRESULT CALLBACK
    procedure(HWND list, UINT message, WPARAM wparam, LPARAM lparam, UINT_PTR id, DWORD_PTR self);
    /// True if the click was on a row's x, and has been dealt with.
    [[nodiscard]] bool clicked(POINT at) const;
    [[nodiscard]] int scaled(int dips) const noexcept;

    const ItemList& m_items;
    Remove m_remove;
    HWND m_list = nullptr;
    UINT m_dpi = USER_DEFAULT_SCREEN_DPI;
};

} // namespace viewport::host::drop

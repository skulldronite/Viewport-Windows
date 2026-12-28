// Helpers for standard Win32 controls: creation, UTF-8 text, fonts and message boxes.

#pragma once

#include <windows.h>

#include <wil/resource.h>

#include <string>
#include <string_view>

namespace viewport::ui {

/// Creates a child control (e.g. L"BUTTON", L"EDIT", L"STATIC"). Position it with move().
[[nodiscard]] HWND create_control(
    HWND parent,
    std::wstring_view class_name,
    std::string_view text,
    DWORD style,
    int id,
    DWORD ex_style = 0
);

void move(HWND control, int x, int y, int width, int height) noexcept;

/// Makes Tab go through the children of `parent` as they are laid out: top to bottom, then
/// left to right. Call once they are positioned.
void order_tabs_by_position(HWND parent);

void set_text(HWND control, std::string_view text);
[[nodiscard]] std::string get_text(HWND control);

/// Appends an entry to a combo box.
void add_list_item(HWND list, const std::wstring& text) noexcept;

/// The system UI font ("Segoe UI" on Windows 10) at `point_size`, scaled for `dpi`.
[[nodiscard]] wil::unique_hfont create_font(UINT dpi, int point_size, bool bold = false);

void set_font(HWND control, HFONT font) noexcept;

/// A modal error message box with UTF-8 text.
void show_error(HWND owner, std::string_view title, std::string_view message);

/// Hardens the process: DLLs load only from System32 and heap corruption terminates the
/// process. Call first thing in wWinMain.
void harden_process() noexcept;

} // namespace viewport::ui

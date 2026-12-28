#include "ui/controls.hpp"

#include <windows.h>

#include <wil/resource.h>

#include <algorithm>
#include <bit>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common/text.hpp"

namespace viewport::ui {

namespace {

constexpr int k_points_per_inch = 72;

[[nodiscard]] std::wstring wide(std::string_view text) {
    return to_wide(text).value_or(L"?");
}

} // namespace

HWND create_control(
    HWND parent,
    std::wstring_view class_name,
    std::string_view text,
    DWORD style,
    int id,
    DWORD ex_style
) {
    const std::wstring class_text{class_name};
    const std::wstring caption = wide(text);
    // Child windows take their control id in the HMENU parameter.
    auto* const menu = std::bit_cast<HMENU>(static_cast<INT_PTR>(id));
    return CreateWindowExW(
        ex_style,
        class_text.c_str(),
        caption.c_str(),
        style | WS_CHILD | WS_VISIBLE,
        0,
        0,
        0,
        0,
        parent,
        menu,
        GetModuleHandleW(nullptr),
        nullptr
    );
}

void move(HWND control, int x, int y, int width, int height) noexcept {
    MoveWindow(control, x, y, width, height, TRUE);
}

void order_tabs_by_position(HWND parent) {
    struct Child {
        LONG top;
        LONG left;
        HWND window;
    };
    std::vector<Child> children;
    for (HWND child = GetWindow(parent, GW_CHILD); child != nullptr;
         child = GetWindow(child, GW_HWNDNEXT)) {
        RECT area{};
        GetWindowRect(child, &area);
        children.push_back({.top = area.top, .left = area.left, .window = child});
    }
    std::ranges::stable_sort(children, {}, [](const Child& child) {
        return std::pair{child.top, child.left};
    });
    // Tab follows the order of the children; each goes behind the ones before it.
    for (const Child& child : children) {
        SetWindowPos(
            child.window, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE
        );
    }
}

void set_text(HWND control, std::string_view text) {
    SetWindowTextW(control, wide(text).c_str());
}

std::string get_text(HWND control) {
    const int length = GetWindowTextLengthW(control);
    if (length <= 0) {
        return {};
    }
    std::vector<wchar_t> buffer(static_cast<std::size_t>(length) + 1);
    const int copied = GetWindowTextW(control, buffer.data(), static_cast<int>(buffer.size()));
    return to_utf8(std::wstring_view{buffer.data(), static_cast<std::size_t>(copied)}).value_or("");
}

void add_list_item(HWND list, const std::wstring& text) noexcept {
    SendMessageW(list, CB_ADDSTRING, 0, std::bit_cast<LPARAM>(text.c_str()));
}

wil::unique_hfont create_font(UINT dpi, int point_size, bool bold) {
    NONCLIENTMETRICSW metrics{};
    metrics.cbSize = sizeof(metrics);
    LOGFONTW font{};
    if (SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0, dpi)
        != FALSE) {
        font = metrics.lfMessageFont;
    }
    font.lfHeight = -MulDiv(point_size, static_cast<int>(dpi), k_points_per_inch);
    font.lfWeight = bold ? FW_SEMIBOLD : FW_NORMAL;
    font.lfQuality = CLEARTYPE_QUALITY;
    return wil::unique_hfont{CreateFontIndirectW(&font)};
}

void set_font(HWND control, HFONT font) noexcept {
    SendMessageW(control, WM_SETFONT, std::bit_cast<WPARAM>(font), TRUE);
}

void show_error(HWND owner, std::string_view title, std::string_view message) {
    MessageBoxW(owner, wide(message).c_str(), wide(title).c_str(), MB_OK | MB_ICONERROR);
}

void harden_process() noexcept {
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32);
    HeapSetInformation(nullptr, HeapEnableTerminationOnCorruption, nullptr, 0);
}

} // namespace viewport::ui

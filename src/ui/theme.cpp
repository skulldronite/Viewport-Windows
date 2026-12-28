#include "ui/theme.hpp"

#include <windows.h>

#include <commctrl.h>
#include <dwmapi.h>
#include <roapi.h>
#include <windows.ui.viewmanagement.h>
#include <winstring.h>

#include <wil/com.h>
#include <wil/resource.h>

#include <array>
#include <bit>
#include <optional>
#include <string_view>

#include "ui/info_button.hpp"
#include "ui/theme_palette.hpp"

namespace viewport::ui::theme {

namespace {

namespace view = ABI::Windows::UI::ViewManagement;

/// The app theme as Windows' UISettings reports it: its foreground colour is light in the dark
/// theme. False if it cannot be asked, and with a high-contrast theme (its own colours rule).
[[nodiscard]] bool query_dark() noexcept {
    HIGHCONTRASTW contrast{.cbSize = sizeof(contrast), .dwFlags = 0, .lpszDefaultScheme = nullptr};
    if (SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0) != FALSE
        && (contrast.dwFlags & HCF_HIGHCONTRASTON) != 0) {
        return false;
    }
    const HRESULT initialized = RoInitialize(RO_INIT_SINGLETHREADED);
    const auto uninitialize = wil::scope_exit([initialized] {
        if (SUCCEEDED(initialized)) {
            RoUninitialize();
        }
    });
    HSTRING_HEADER header{};
    HSTRING name = nullptr;
    constexpr std::wstring_view k_class = L"Windows.UI.ViewManagement.UISettings";
    wil::com_ptr_nothrow<IInspectable> instance;
    if (FAILED(WindowsCreateStringReference(
            k_class.data(), static_cast<UINT32>(k_class.size()), &header, &name
        ))
        || FAILED(RoActivateInstance(name, instance.put()))) {
        return false;
    }
    const auto settings = instance.try_query<view::IUISettings3>();
    ABI::Windows::UI::Color foreground{};
    if (!settings || FAILED(settings->GetColorValue(view::UIColorType_Foreground, &foreground))) {
        return false;
    }
    constexpr int k_middle = 128;
    return (foreground.R + foreground.G + foreground.B) / 3 > k_middle;
}

[[nodiscard]] bool& state() noexcept {
    static bool k_dark = query_dark();
    return k_dark;
}

[[nodiscard]] bool has_class(HWND control, std::wstring_view expected) noexcept {
    std::array<wchar_t, 32> name{};
    const int length = GetClassNameW(control, name.data(), static_cast<int>(name.size()));
    return length > 0
           && CompareStringOrdinal(
                  name.data(), length, expected.data(), static_cast<int>(expected.size()), TRUE
              ) == CSTR_EQUAL;
}

BOOL CALLBACK attach_child(HWND control, LPARAM /*unused*/) noexcept {
    if (has_class(control, WC_EDITW) || has_class(control, WC_COMBOBOXW)) {
        // A combo box's own edit field is painted through the combo box.
        if (!has_class(GetParent(control), WC_COMBOBOXW)) {
            attach_field(control);
        }
    } else if (has_class(control, TRACKBAR_CLASSW)) {
        // A slider keeps a picture of its background; setting its range renews it.
        const LRESULT minimum = SendMessageW(control, TBM_GETRANGEMIN, 0, 0);
        SendMessageW(control, TBM_SETRANGEMIN, TRUE, minimum);
    }
    return TRUE;
}

/// Label and field colours, for the WM_CTLCOLOR* messages of a window.
[[nodiscard]] std::optional<LRESULT>
control_colours(UINT message, HDC device, HWND control) noexcept {
    // Disabled edit boxes report as labels, and keep a field's look.
    const bool field = message != WM_CTLCOLORSTATIC || has_class(control, WC_EDITW);
    const bool muted = GetWindowLongPtrW(control, GWLP_USERDATA) != 0;
    COLORREF background = 0;
    if (dark()) {
        background = field ? k_field : k_window;
        SetTextColor(device, muted ? k_text_muted : k_text);
    } else if (field) {
        return std::nullopt;
    } else {
        background = GetSysColor(COLOR_WINDOW);
        SetTextColor(device, GetSysColor(muted ? COLOR_GRAYTEXT : COLOR_WINDOWTEXT));
    }
    SetBkColor(device, background);
    SetDCBrushColor(device, background);
    return std::bit_cast<LRESULT>(GetStockObject(DC_BRUSH));
}

} // namespace

bool dark() noexcept {
    return state();
}

void fill(HDC device, const RECT& area, COLORREF colour) noexcept {
    SetDCBrushColor(device, colour);
    FillRect(device, &area, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
}

void frame(HDC device, const RECT& area, COLORREF colour) noexcept {
    SetDCBrushColor(device, colour);
    FrameRect(device, &area, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
}

void apply_title_bar(HWND window) noexcept {
    const BOOL use = dark() ? TRUE : FALSE;
    // Windows 10 before 2004 does not know the attribute and keeps the light title bar.
    DwmSetWindowAttribute(window, DWMWA_USE_IMMERSIVE_DARK_MODE, &use, sizeof(use));
    // Windows 10 redraws a shown title bar only when its activation changes.
    const bool active = GetActiveWindow() == window;
    SendMessageW(window, WM_NCACTIVATE, active ? FALSE : TRUE, 0);
    SendMessageW(window, WM_NCACTIVATE, active ? TRUE : FALSE, 0);
}

void attach(HWND window) noexcept {
    apply_title_bar(window);
    EnumChildWindows(window, &attach_child, 0);
    RedrawWindow(
        window, nullptr, nullptr, RDW_ERASE | RDW_FRAME | RDW_INVALIDATE | RDW_ALLCHILDREN
    );
}

void follow_changes(HWND window, UINT message, LPARAM lparam) noexcept {
    bool changed = message == WM_SYSCOLORCHANGE; // high contrast switched on or off
    if (message == WM_SETTINGCHANGE && lparam != 0) {
        const std::wstring_view what{std::bit_cast<const wchar_t*>(lparam)};
        changed = what == L"ImmersiveColorSet";
    }
    if (changed) {
        state() = query_dark();
        attach(window);
    }
}

std::optional<LRESULT>
on_message(HWND window, UINT message, WPARAM wparam, LPARAM lparam) noexcept {
    switch (message) {
        case WM_SETTINGCHANGE:
        case WM_SYSCOLORCHANGE:
            follow_changes(window, message, lparam);
            return std::nullopt;
        case WM_ERASEBKGND: {
            if (!dark()) {
                return std::nullopt;
            }
            RECT client{};
            GetClientRect(window, &client);
            fill(std::bit_cast<HDC>(wparam), client, k_window);
            return 1;
        }
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLOREDIT:
        case WM_CTLCOLORLISTBOX:
            return control_colours(
                message, std::bit_cast<HDC>(wparam), std::bit_cast<HWND>(lparam)
            );
        case WM_DRAWITEM:
            if (draw_info_button(*std::bit_cast<const DRAWITEMSTRUCT*>(lparam), dark())) {
                return TRUE;
            }
            return std::nullopt;
        case WM_NOTIFY: {
            const auto* header = std::bit_cast<const NMHDR*>(lparam);
            if (!dark() || header->code != NM_CUSTOMDRAW) {
                return std::nullopt;
            }
            return draw_control(*std::bit_cast<const NMCUSTOMDRAW*>(lparam));
        }
        default:
            return std::nullopt;
    }
}

COLORREF accent() noexcept {
    return dark() ? k_accent : GetSysColor(COLOR_HIGHLIGHT);
}

ListColours list_colours() noexcept {
    if (dark()) {
        return {
            .back = k_field,
            .selected = k_button_hot,
            .text = k_text,
            .selected_text = k_text,
            .muted = k_text_muted,
        };
    }
    return {
        .back = GetSysColor(COLOR_WINDOW),
        .selected = GetSysColor(COLOR_HIGHLIGHT),
        .text = GetSysColor(COLOR_WINDOWTEXT),
        .selected_text = GetSysColor(COLOR_HIGHLIGHTTEXT),
        .muted = GetSysColor(COLOR_GRAYTEXT),
    };
}

void set_muted(HWND label) noexcept {
    SetWindowLongPtrW(label, GWLP_USERDATA, 1);
}

} // namespace viewport::ui::theme

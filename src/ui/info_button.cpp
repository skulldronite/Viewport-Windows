#include "ui/info_button.hpp"

#include <windows.h>

#include <commctrl.h>
#include <d2d1.h>

#include <wil/com.h>

#include <algorithm>

#include "ui/controls.hpp"
#include "ui/theme_palette.hpp"

namespace viewport::ui {

namespace {

constexpr UINT_PTR k_subclass = 2;
/// Window property that marks the button, set while the mouse is over it.
constexpr const wchar_t* k_hot_property = L"Viewport.InfoButtonHot";
constexpr const wchar_t* k_mark_property = L"Viewport.InfoButton";

// Proportions of the icon, as fractions of the button's side.
constexpr float k_radius = 0.40F;
constexpr float k_stroke = 0.07F;
constexpr float k_focused_stroke = 1.6F; ///< Times the ordinary one, with the keyboard.
constexpr float k_dot_radius = 0.06F;
constexpr float k_dot_rise = 0.19F;
constexpr float k_stem_width = 0.11F;
constexpr float k_stem_top = -0.06F;
constexpr float k_stem_bottom = 0.22F;

[[nodiscard]] D2D1_COLOR_F colour(COLORREF value) noexcept {
    constexpr float k_full = 255.0F;
    return D2D1::ColorF(
        static_cast<float>(GetRValue(value)) / k_full,
        static_cast<float>(GetGValue(value)) / k_full,
        static_cast<float>(GetBValue(value)) / k_full
    );
}

struct Colours {
    COLORREF background;
    COLORREF ink;
};

[[nodiscard]] Colours colours_for(InfoIconState state) noexcept {
    const COLORREF background = state.dark ? theme::k_window : GetSysColor(COLOR_WINDOW);
    if (state.hot || state.pressed || state.focused) {
        return {
            .background = background,
            .ink = state.dark ? theme::k_accent : GetSysColor(COLOR_HOTLIGHT),
        };
    }
    return {
        .background = background,
        .ink = state.dark ? theme::k_text : GetSysColor(COLOR_WINDOWTEXT),
    };
}

[[nodiscard]] ID2D1Factory* factory() noexcept {
    static const auto k_created = [] {
        wil::com_ptr_nothrow<ID2D1Factory> result;
        // A failure leaves it null, and the button blank.
        static_cast<void>(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, result.put()));
        return result;
    }();
    return k_created.get();
}

void paint(
    ID2D1RenderTarget& target,
    ID2D1SolidColorBrush& brush,
    float side,
    D2D1_POINT_2F centre,
    InfoIconState state,
    const Colours& used
) noexcept {
    const D2D1_ELLIPSE circle = D2D1::Ellipse(centre, side * k_radius, side * k_radius);
    const float stroke = std::max(1.0F, side * k_stroke);
    D2D1_COLOR_F letter = colour(used.ink);
    if (state.pressed) { // filled while held, with the i cut out of it
        target.FillEllipse(circle, &brush);
        letter = colour(used.background);
    } else {
        target.DrawEllipse(circle, &brush, state.focused ? stroke * k_focused_stroke : stroke);
    }
    brush.SetColor(letter);
    const float dot = side * k_dot_radius;
    target.FillEllipse(
        D2D1::Ellipse(D2D1::Point2F(centre.x, centre.y - (side * k_dot_rise)), dot, dot), &brush
    );
    const float half = side * k_stem_width / 2;
    const D2D1_RECT_F stem = D2D1::RectF(
        centre.x - half,
        centre.y + (side * k_stem_top),
        centre.x + half,
        centre.y + (side * k_stem_bottom)
    );
    target.FillRoundedRectangle(D2D1::RoundedRect(stem, half / 2, half / 2), &brush);
}

LRESULT CALLBACK track_hover(
    HWND button,
    UINT message,
    WPARAM wparam,
    LPARAM lparam,
    UINT_PTR subclass,
    DWORD_PTR /*reference*/
) noexcept {
    if (message == WM_MOUSEMOVE && GetPropW(button, k_hot_property) == nullptr) {
        TRACKMOUSEEVENT leave{
            .cbSize = sizeof(leave),
            .dwFlags = TME_LEAVE,
            .hwndTrack = button,
            .dwHoverTime = 0,
        };
        TrackMouseEvent(&leave);
        SetPropW(button, k_hot_property, button); // any non-null value
        InvalidateRect(button, nullptr, FALSE);
    } else if (message == WM_MOUSELEAVE) {
        RemovePropW(button, k_hot_property);
        InvalidateRect(button, nullptr, FALSE);
    } else if (message == WM_NCDESTROY) {
        RemovePropW(button, k_hot_property);
        RemovePropW(button, k_mark_property);
        RemoveWindowSubclass(button, &track_hover, subclass);
    }
    return DefSubclassProc(button, message, wparam, lparam);
}

} // namespace

void draw_info_icon(HDC device, const RECT& area, InfoIconState state) noexcept {
    const Colours used = colours_for(state);
    wil::com_ptr_nothrow<ID2D1DCRenderTarget> target;
    // 96 DPI makes one unit one pixel; the area given is already scaled.
    const auto properties = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_DEFAULT,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE),
        static_cast<float>(USER_DEFAULT_SCREEN_DPI),
        static_cast<float>(USER_DEFAULT_SCREEN_DPI)
    );
    wil::com_ptr_nothrow<ID2D1SolidColorBrush> brush;
    if (factory() == nullptr || FAILED(factory()->CreateDCRenderTarget(&properties, target.put()))
        || FAILED(target->BindDC(device, &area))
        || FAILED(target->CreateSolidColorBrush(colour(used.ink), brush.put()))) {
        return;
    }
    const auto width = static_cast<float>(area.right - area.left);
    const auto height = static_cast<float>(area.bottom - area.top);
    target->BeginDraw();
    target->Clear(colour(used.background));
    paint(
        *target, *brush, std::min(width, height), D2D1::Point2F(width / 2, height / 2), state, used
    );
    static_cast<void>(target->EndDraw()); // nothing to do about a failed picture
}

HWND create_info_button(HWND parent, int id) noexcept {
    // The text is what screen readers say; it is not drawn.
    HWND button =
        create_control(parent, L"BUTTON", "About Viewport", BS_OWNERDRAW | WS_TABSTOP, id);
    SetPropW(button, k_mark_property, button);
    SetWindowSubclass(button, &track_hover, k_subclass, 0);
    return button;
}

bool draw_info_button(const DRAWITEMSTRUCT& item, bool dark) noexcept {
    if (item.CtlType != ODT_BUTTON || GetPropW(item.hwndItem, k_mark_property) == nullptr) {
        return false;
    }
    draw_info_icon(
        item.hDC,
        item.rcItem,
        {
            .hot = GetPropW(item.hwndItem, k_hot_property) != nullptr,
            .pressed = (item.itemState & ODS_SELECTED) != 0,
            .focused = (item.itemState & ODS_FOCUS) != 0 && (item.itemState & ODS_NOFOCUSRECT) == 0,
            .dark = dark,
        }
    );
    return true;
}

} // namespace viewport::ui

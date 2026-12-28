#include "ui/confirm.hpp"

#include <windows.h>

#include <wil/resource.h>

#include <optional>
#include <string>

#include "common/log.hpp"
#include "common/text.hpp"
#include "ui/controls.hpp"
#include "ui/modal.hpp"
#include "ui/theme.hpp"
#include "ui/window.hpp"

namespace viewport::ui {

namespace {

constexpr int k_width = 420; ///< Device-independent pixels, as are those below.
constexpr int k_margin = 20;
constexpr int k_gap = 10;
constexpr int k_button_width = 120;
constexpr int k_button_height = 30;
constexpr int k_headline_points = 11;
constexpr int k_body_points = 9;
/// Enter with no button in focus sends IDOK; like Escape (IDCANCEL), it keeps.
constexpr int k_keep_id = IDCANCEL;
constexpr int k_close_id = 100;

class ConfirmWindow : public Window {
public:
    ConfirmWindow() = default;

    [[nodiscard]] bool ask(HWND owner, const std::wstring& title, const Question& question) {
        constexpr DWORD k_style = WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN;
        if (auto made = create_window({
                .class_name = L"Viewport.Confirm",
                .title = title,
                .style = k_style,
                .ex_style = WS_EX_DLGMODALFRAME,
                .width_dips = k_width,
                .height_dips = k_width / 2,
                .owner = owner,
            });
            !made) {
            log::warning("the question could not be shown: {}", made.error().message());
            return false; // nothing is thrown away unasked
        }
        create_controls(question);
        lay_out(question);
        theme::attach(handle());
        center_over(handle(), owner);
        SetFocus(m_keep);
        run_modal(owner, handle());
        return m_close_chosen;
    }

protected:
    std::optional<LRESULT> on_message(UINT message, WPARAM wparam, LPARAM lparam) override {
        if (const auto themed = theme::on_message(handle(), message, wparam, lparam)) {
            return themed;
        }
        if (message == WM_COMMAND) {
            const int id = LOWORD(wparam);
            if (id == k_close_id || id == k_keep_id || id == IDOK) {
                m_close_chosen = id == k_close_id;
                close_modal(handle());
                return 0;
            }
        } else if (message == WM_CLOSE) {
            close_modal(handle());
            return 0;
        }
        return std::nullopt;
    }

private:
    void create_controls(const Question& question) {
        const auto utf8 = [](const std::wstring& text) {
            return to_utf8(text).value_or(std::string{});
        };
        m_headline =
            create_control(handle(), L"STATIC", utf8(question.headline), SS_LEFT | SS_NOPREFIX, 0);
        m_body = create_control(handle(), L"STATIC", utf8(question.body), SS_LEFT | SS_NOPREFIX, 0);
        m_keep = create_control(
            handle(), L"BUTTON", utf8(question.keep), BS_DEFPUSHBUTTON | WS_TABSTOP, k_keep_id
        );
        m_go = create_control(
            handle(), L"BUTTON", utf8(question.close), BS_PUSHBUTTON | WS_TABSTOP, k_close_id
        );
    }

    /// The height `text` needs when wrapped to `width` in `font`.
    [[nodiscard]] int height_of(const std::wstring& text, HFONT font, int width) const noexcept {
        const auto device = wil::GetDC(handle());
        const auto chosen = wil::SelectObject(device.get(), font);
        RECT area{.left = 0, .top = 0, .right = width, .bottom = 0};
        DrawTextW(device.get(), text.c_str(), -1, &area, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
        return area.bottom;
    }

    void lay_out(const Question& question) {
        m_headline_font = create_font(dpi(), k_headline_points, true);
        m_body_font = create_font(dpi(), k_body_points);
        set_font(m_headline, m_headline_font.get());
        for (HWND control : {m_body, m_keep, m_go}) {
            set_font(control, m_body_font.get());
        }
        const int margin = scale(k_margin);
        const int gap = scale(k_gap);
        const int width = scale(k_width) - (2 * margin);
        const int headline = height_of(question.headline, m_headline_font.get(), width);
        const int body = height_of(question.body, m_body_font.get(), width);
        const int buttons = margin + headline + gap + body + margin;
        const int button = scale(k_button_width);
        move(m_headline, margin, margin, width, headline);
        move(m_body, margin, margin + headline + gap, width, body);
        const int right = margin + width - button;
        move(m_keep, right - gap - button, buttons, button, scale(k_button_height));
        move(m_go, right, buttons, button, scale(k_button_height));
        RECT frame{
            .left = 0,
            .top = 0,
            .right = scale(k_width),
            .bottom = buttons + scale(k_button_height) + margin,
        };
        AdjustWindowRectExForDpi(
            &frame,
            static_cast<DWORD>(GetWindowLongPtrW(handle(), GWL_STYLE)),
            FALSE,
            static_cast<DWORD>(GetWindowLongPtrW(handle(), GWL_EXSTYLE)),
            dpi()
        );
        SetWindowPos(
            handle(),
            nullptr,
            0,
            0,
            frame.right - frame.left,
            frame.bottom - frame.top,
            SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE
        );
    }

    HWND m_headline = nullptr;
    HWND m_body = nullptr;
    HWND m_keep = nullptr;
    HWND m_go = nullptr;
    wil::unique_hfont m_headline_font;
    wil::unique_hfont m_body_font;
    bool m_close_chosen = false;
};

} // namespace

bool confirm(HWND owner, const std::wstring& title, const Question& question) {
    if (IsIconic(owner) != FALSE) {
        ShowWindow(owner, SW_RESTORE); // a question over a minimised window would not be seen
    }
    ConfirmWindow window;
    return window.ask(owner, title, question);
}

} // namespace viewport::ui

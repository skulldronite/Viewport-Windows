// The client's connect window: the host's address, the PIN, the "keep this PC awake"
// option, Connect/Disconnect and a status line.
//
// The session itself (connecting, the stream, reconnecting) is the SessionController's job; this
// window only shows it. While the stream plays, the window is hidden; it returns with the reason
// when the session ends.

#pragma once

#include <windows.h>

#include <wil/resource.h>

#include <array>
#include <atomic>
#include <memory>
#include <optional>
#include <string>

#include "client/session_controller.hpp"
#include "client/settings.hpp"
#include "client/ui/address_picker.hpp"
#include "client/ui/option_boxes.hpp"
#include "client/ui/quality_options.hpp"
#include "common/error.hpp"
#include "ui/window.hpp"

namespace viewport::client {

class ConnectWindow final : public ui::Window {
public:
    [[nodiscard]] static Result<std::unique_ptr<ConnectWindow>> create();

    ConnectWindow(const ConnectWindow&) = delete;
    ConnectWindow& operator=(const ConnectWindow&) = delete;
    ConnectWindow(ConnectWindow&&) = delete;
    ConnectWindow& operator=(ConnectWindow&&) = delete;
    ~ConnectWindow() override;

    void show(int show_command) const noexcept;

protected:
    std::optional<LRESULT> on_message(UINT message, WPARAM wparam, LPARAM lparam) override;
    void on_scale_changed() override;

private:
    ConnectWindow();

    void create_controls();
    void apply_fonts();
    void layout() const;
    /// Passes the settings that can change at any time on to the controller.
    void apply_settings();
    void on_connect_clicked();
    void show_stage(SessionController::Stage stage);
    void set_status(const std::string& text) const;
    /// Posts the controller's wake-up; safe from any thread.
    void wake() const noexcept;

    /// Where other threads post notifications; cleared when the window is destroyed.
    std::atomic<HWND> m_post_target{nullptr};
    ClientSettings m_settings;
    std::unique_ptr<SessionController> m_controller; ///< Created with the window.

    HWND m_title = nullptr;
    HWND m_about = nullptr;           ///< The info button.
    std::array<HWND, 3> m_headings{}; ///< Picture, video, sound and sharing.
    AddressPicker m_address;
    HWND m_pin_label = nullptr;
    HWND m_pin = nullptr;
    QualityOptions m_quality;
    OptionBoxes m_boxes;
    HWND m_connect = nullptr;
    HWND m_status = nullptr;

    wil::unique_hfont m_title_font;
    wil::unique_hfont m_body_font;
    wil::unique_hfont m_heading_font;
};

} // namespace viewport::client

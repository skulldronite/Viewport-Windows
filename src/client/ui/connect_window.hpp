// The client's connect window: the host's address, the PIN, Connect/Disconnect and a status line.
//
// Connecting blocks for up to several seconds, so it runs on a worker thread; results and session
// events reach the window as posted messages and are applied on the window's own thread.

#pragma once

#include <windows.h>

#include <wil/resource.h>

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

#include "common/error.hpp"
#include "protocol/control_messages.hpp"
#include "session/client_session.hpp"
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

private:
    enum class Stage : std::uint8_t {
        Idle,
        Connecting,
        Connected,
    };

    ConnectWindow() = default;

    void create_controls();
    void apply_fonts();
    void layout() const;
    void on_connect_clicked();
    void on_connect_finished();
    void on_session_event();
    void set_stage(Stage stage);
    void set_status(const std::string& text) const;
    void post(UINT message) const noexcept;

    Stage m_stage = Stage::Idle;
    std::unique_ptr<session::ClientSession> m_session;
    std::jthread m_connect_worker;

    std::mutex m_mutex; ///< Guards the fields below, written by the worker and session threads.
    std::optional<Result<std::unique_ptr<session::ClientSession>>> m_connect_result;
    std::optional<std::string> m_session_status;
    bool m_session_ended = false;
    /// Where other threads post notifications; cleared when the window is destroyed.
    std::atomic<HWND> m_post_target{nullptr};

    HWND m_title = nullptr;
    HWND m_address_label = nullptr;
    HWND m_address = nullptr;
    HWND m_pin_label = nullptr;
    HWND m_pin = nullptr;
    HWND m_connect = nullptr;
    HWND m_status = nullptr;

    wil::unique_hfont m_title_font;
    wil::unique_hfont m_body_font;
};

} // namespace viewport::client

// The client's connect window: the host's address, the PIN, Connect/Disconnect and a status line.
//
// Connecting blocks for up to several seconds, so it runs on a worker thread; results and session
// events reach the window as posted messages and are applied on the window's own thread. While
// the stream plays, this window is hidden; it returns with the reason when the session ends.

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

#include "client/session_mailbox.hpp"
#include "client/stream_player.hpp"
#include "client/video/video_device.hpp"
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

    /// What the connect worker hands back: the session and the GPU it will be decoded on.
    struct Connection {
        std::unique_ptr<session::ClientSession> session;
        VideoDevice device;
    };

    ConnectWindow();

    /// Runs on the connect worker: finds the decoders, then connects and authenticates.
    [[nodiscard]] static Result<Connection> open_connection(
        const net::Endpoint& host, const crypto::Pin& pin, session::ClientSessionEvents events
    );

    void create_controls();
    void apply_fonts();
    void layout() const;
    void on_connect_clicked();
    void on_connect_finished();
    void on_session_event();
    void start_stream(const protocol::StreamStarted& stream);
    /// Applies the host's latest cursor news to the stream window.
    void update_cursor(SessionMailbox::Mail& mail);
    /// Stops the stream and the session, and shows this window again.
    void end_session();
    void set_stage(Stage stage);
    void set_status(const std::string& text) const;
    void post(UINT message) const noexcept;

    Stage m_stage = Stage::Idle;
    /// Where other threads post notifications; cleared when the window is destroyed.
    std::atomic<HWND> m_post_target{nullptr};
    SessionMailbox m_mailbox; ///< Before the session, which reports into it.
    VideoDevice m_device;
    std::unique_ptr<session::ClientSession> m_session;
    std::unique_ptr<StreamPlayer> m_player; ///< After m_session: it must be destroyed first.
    std::jthread m_connect_worker;

    std::mutex m_mutex; ///< Guards m_connect_result, written by the connect worker.
    std::optional<Result<Connection>> m_connect_result;

    /// The host's cursor as last reported, applied to each new stream window.
    std::optional<protocol::CursorShape> m_cursor;
    bool m_cursor_visible = true;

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

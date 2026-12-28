// The host's main window: status, the session PIN, this PC's addresses, and the New PIN /
// Disconnect / Send To PC buttons. Closing it shuts the host down.
//
// The show_*() members may be called from any thread (the server's callbacks): they update a
// locked status snapshot and post a message, and the window repaints on its own thread.

#pragma once

#include <windows.h>

#include <wil/resource.h>

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "common/error.hpp"
#include "crypto/pin.hpp"
#include "net/endpoint.hpp"
#include "ui/window.hpp"

namespace viewport::host {

class HostWindow final : public ui::Window {
public:
    struct Actions {
        std::function<void()> new_pin;
        std::function<void()> disconnect;
        /// Opens the "Send To PC" window.
        std::function<void()> send_to;
        /// Asked before the window closes; false keeps it. Not asked when Windows shuts down.
        std::function<bool()> may_close;
    };

    [[nodiscard]] static Result<std::unique_ptr<HostWindow>>
    create(Actions actions, const std::vector<net::LocalAddress>& addresses);

    HostWindow(const HostWindow&) = delete;
    HostWindow& operator=(const HostWindow&) = delete;
    HostWindow(HostWindow&&) = delete;
    HostWindow& operator=(HostWindow&&) = delete;
    ~HostWindow() override = default;

    void show(int show_command) const noexcept;

    // Thread-safe status updates.
    void show_pin(const crypto::Pin& pin);
    void show_connected(const net::Endpoint& client);
    void show_disconnected(const std::string& reason);
    /// The connection to `client` was lost; the session waits for it to come back.
    void show_waiting(const net::Endpoint& client);
    void show_event(const std::string& event);

private:
    struct Status {
        std::string pin;
        bool connected = false;
        bool present = false; ///< Connected, and not waiting for it to come back.
        std::string headline = "Waiting for the other PC to connect";
        std::string event;
    };

    HostWindow(Actions actions, std::string addresses);

protected:
    std::optional<LRESULT> on_message(UINT message, WPARAM wparam, LPARAM lparam) override;
    void on_scale_changed() override;

private:
    void create_controls();
    void apply_fonts();
    void layout() const;
    void refresh();
    void close();
    void request_refresh() const noexcept;
    template <typename Update>
    void update_status(Update update);

    Actions m_actions;
    std::string m_addresses;

    std::mutex m_status_mutex;
    Status m_status;
    /// Where show_*() post refresh requests; cleared when the window is destroyed.
    std::atomic<HWND> m_post_target{nullptr};

    HWND m_headline = nullptr;
    HWND m_pin_label = nullptr;
    HWND m_pin = nullptr;
    HWND m_address_label = nullptr;
    HWND m_address_list = nullptr;
    HWND m_new_pin_button = nullptr;
    HWND m_disconnect_button = nullptr;
    HWND m_send_button = nullptr;
    HWND m_event = nullptr;
    HWND m_about = nullptr; ///< The info button.
    bool m_asking = false;  ///< may_close is being asked.

    wil::unique_hfont m_headline_font;
    wil::unique_hfont m_body_font;
    wil::unique_hfont m_pin_font;
    wil::unique_hfont m_small_font;
};

} // namespace viewport::host

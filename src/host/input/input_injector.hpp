// Turns the client's input events into real input on the host with SendInput.
//
// Events from one datagram go to Windows in a single SendInput call, so moves, clicks and keys
// keep their order and are never interleaved with the host user's own input. The injector
// remembers which keys and buttons are held, so release_all() can lift every one of them when a
// session ends: nothing stays stuck on the host, whatever happened to the network.

#pragma once

#include <windows.h>

#include <cstdint>
#include <functional>
#include <mutex>
#include <set>
#include <span>
#include <utility>
#include <vector>

#include "protocol/input_events.hpp"

namespace viewport::host {

/// Where absolute pointer positions land, in physical pixels.
struct DesktopGeometry {
    RECT captured{};        ///< The monitor being streamed; MouseMove 0..65535 spans it.
    RECT virtual_desktop{}; ///< All monitors; SendInput's absolute coordinates span it.
};

/// The primary monitor (the one the host captures) and the virtual desktop, right now.
[[nodiscard]] DesktopGeometry current_desktop_geometry() noexcept;

/// The SendInput record for one event.
[[nodiscard]] INPUT
to_native_input(const protocol::InputEvent& event, const DesktopGeometry& desktop);

class InputInjector {
public:
    /// Delivers input records to Windows; returns how many were accepted (as SendInput does).
    using Sender = std::function<UINT(std::span<INPUT>)>;
    using GeometrySource = std::function<DesktopGeometry()>;

    /// The defaults inject for real; tests pass fakes.
    explicit InputInjector(
        Sender sender = &send_to_windows, GeometrySource geometry = &current_desktop_geometry
    );

    /// Injects `events` in order. Safe from any thread.
    void apply(std::span<const protocol::InputEvent> events);

    /// Releases every key and mouse button the client is holding. Safe from any thread.
    void release_all();

    [[nodiscard]] static UINT send_to_windows(std::span<INPUT> inputs) noexcept;

private:
    void track(const protocol::InputEvent& event);
    void send(std::vector<INPUT>& inputs);

    Sender m_sender;
    GeometrySource m_geometry;

    std::mutex m_mutex; ///< Guards the fields below and orders injection between threads.
    std::set<std::pair<std::uint8_t, bool>> m_keys_down; ///< (scan code, extended).
    std::set<protocol::MouseButton> m_buttons_down;
};

} // namespace viewport::host

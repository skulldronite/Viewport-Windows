// The window's end of the pipe to the host window.

#pragma once

#include <windows.h>

#include <wil/resource.h>

#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "host/drop/host_messages.hpp"
#include "host/drop/tile_messages.hpp"

namespace viewport::host::drop {

class HostPipe {
public:
    HostPipe() = default;
    HostPipe(const HostPipe&) = delete;
    HostPipe& operator=(const HostPipe&) = delete;
    HostPipe(HostPipe&&) = delete;
    HostPipe& operator=(HostPipe&&) = delete;
    ~HostPipe();

    /// False if there is no host window listening.
    [[nodiscard]] bool open(const wchar_t* name);
    /// Reads what the host says on a thread of its own; `window` is posted `message` when there
    /// is something to take().
    void listen(HWND window, UINT message);
    /// False if it could not be sent. One thread at a time.
    [[nodiscard]] bool send(const std::wstring& request) noexcept;
    [[nodiscard]] std::vector<TileStatus> take();
    [[nodiscard]] std::vector<LogRows> take_rows();
    /// What the host window kept, once it has arrived.
    [[nodiscard]] std::optional<Restore> take_restore();
    /// Whether the user asked for the window again.
    [[nodiscard]] bool take_front();

private:
    void run(HWND window, UINT message);
    void keep(HostMessage heard, HWND window, UINT message);

    wil::unique_hfile m_pipe;
    wil::unique_event_nothrow m_stop;
    std::mutex m_mutex; ///< Guards the four below.
    std::vector<TileStatus> m_statuses;
    std::vector<LogRows> m_rows;
    std::optional<Restore> m_restore;
    bool m_front = false;
    std::thread m_thread;
};

} // namespace viewport::host::drop

// The host window's side of the drop tile.
//
// Windows does not let an ordinary Explorer window drag onto an elevated one, so the tile is a
// small program of its own (ViewportDropTile.exe) that runs as the user at the screen, not
// elevated. It only reports the paths dropped on it, over a pipe that only this process serves
// and only that program is accepted on; the files themselves are read here as that user.

#pragma once

#include <windows.h>

#include <wil/resource.h>

#include <filesystem>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

#include "common/error.hpp"

namespace viewport::host::drop {

/// Thread-safe.
class DropTile {
public:
    /// Called on the tile's thread with what was dropped on it.
    using Dropped = std::function<void(std::vector<std::filesystem::path>)>;

    DropTile(std::filesystem::path program, Dropped dropped)
        : m_program{std::move(program)}, m_dropped{std::move(dropped)} {}
    DropTile(const DropTile&) = delete;
    DropTile& operator=(const DropTile&) = delete;
    DropTile(DropTile&&) = delete;
    DropTile& operator=(DropTile&&) = delete;
    ~DropTile() { hide(); }

    /// Starts the tile's program if it is not running, or again if it runs with the other
    /// kind of taskbar icon.
    [[nodiscard]] Status show(bool own_icon = false);
    /// Ends it.
    void hide() noexcept;

private:
    /// Reads drops from the process 	ile, and from no other.
    void listen(HANDLE pipe, DWORD tile) const;
    /// hide() with the mutex held.
    void end() noexcept;

    std::filesystem::path m_program;
    Dropped m_dropped;
    std::mutex m_mutex; ///< Guards everything below.
    wil::unique_event_nothrow m_stop;
    wil::unique_hfile m_pipe;
    wil::unique_handle m_job; ///< Ends the tile's process when it closes.
    std::thread m_thread;
    bool m_own_icon = false;
};

} // namespace viewport::host::drop

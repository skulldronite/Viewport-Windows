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
#include <span>
#include <thread>
#include <vector>

#include "common/error.hpp"
#include "host/drop/send_log.hpp"
#include "host/drop/tile_messages.hpp"

namespace viewport::host::drop {

/// Thread-safe.
class DropTile {
public:
    /// Called on the tile's thread with what is to be sent; false if it cannot be.
    using Dropped = std::function<bool(std::uint32_t ticket, std::vector<std::filesystem::path>)>;
    /// Called on the tile's thread when a sending is to stop.
    using Cancelled = std::function<void(std::uint32_t ticket)>;

    DropTile(std::filesystem::path program, Dropped dropped, Cancelled cancelled = {})
        : m_program{std::move(program)},
          m_dropped{std::move(dropped)},
          m_cancelled{std::move(cancelled)} {}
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
    /// Tells the tile how a sending fares; nothing if it is not running.
    void report(const TileStatus& status) noexcept;
    /// What a sending consists of, for the send log.
    void listed(std::uint32_t ticket, std::span<const protocol::OfferedFile> files);

private:
    /// Reads drops from the process 	ile, and from no other.
    void listen(HANDLE pipe, DWORD tile);
    /// Acts on one message of the tile.
    void take(std::wstring_view message);
    /// Sends the rows asked for.
    void answer(const LogRequest& request);
    /// Writes to the tile, waiting no longer than `wait_ms`; nothing if it is not there.
    void write(std::span<const std::byte> message, DWORD wait_ms) noexcept;
    /// hide() with the mutex held.
    void end() noexcept;

    std::filesystem::path m_program;
    Dropped m_dropped;
    Cancelled m_cancelled;
    SendLog m_log;                ///< Kept while the tile comes and goes.
    std::mutex m_report_mutex;    ///< Guards m_report_to; taken after m_mutex.
    HANDLE m_report_to = nullptr; ///< The pipe, once the tile is on it.
    std::mutex m_mutex;           ///< Guards everything below.
    wil::unique_event_nothrow m_stop;
    wil::unique_hfile m_pipe;
    wil::unique_handle m_job; ///< Ends the tile's process when it closes.
    std::thread m_thread;
    bool m_own_icon = false;
};

} // namespace viewport::host::drop

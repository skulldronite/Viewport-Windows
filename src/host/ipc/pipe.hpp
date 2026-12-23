// The named pipe between the host window (server) and its agent (client), carrying whole
// messages: u32 little-endian length, then the message.
//
// Only SYSTEM and Administrators can open it (see PipeAccess), never from another computer, and
// there is one instance with an unguessable name, so it cannot be squatted or joined twice. The
// client lets the server identify it but not impersonate it: the agent is SYSTEM, and must not
// lend that to whoever holds the other end. Each end then checks who the other is (peer.hpp).
//
// I/O is overlapped, so one thread can wait for a message while others send.

#pragma once

#include <windows.h>

#include <wil/resource.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <vector>

#include "common/error.hpp"

namespace viewport::host::ipc {

enum class PipeAccess : std::uint8_t {
    Administrators, ///< SYSTEM and elevated Administrators.
    CurrentUser,    ///< Those and this user: development builds and tests run unelevated.
};

/// A peer that takes this long to accept a message is stuck.
inline constexpr std::chrono::milliseconds k_send_timeout{5'000};

/// One connected end.
class PipeConnection {
public:
    /// Takes over a connected, overlapped, byte-mode pipe handle.
    [[nodiscard]] static Result<std::unique_ptr<PipeConnection>> adopt(wil::unique_hfile pipe);

    PipeConnection(const PipeConnection&) = delete;
    PipeConnection& operator=(const PipeConnection&) = delete;
    PipeConnection(PipeConnection&&) = delete;
    PipeConnection& operator=(PipeConnection&&) = delete;
    ~PipeConnection() = default;

    /// Sends one message of 1..k_max_message_size bytes. Safe to call from several threads.
    /// Any failure closes the connection, since part of a message may have gone.
    [[nodiscard]] Status send(std::span<const std::byte> message);

    /// Waits for the next message and puts it in `message`. Call from a single thread.
    /// ErrorKind::Closed once either side has closed.
    [[nodiscard]] Status receive(std::vector<std::byte>& message);

    /// Makes waiting and later calls fail with ErrorKind::Closed. Safe from any thread.
    void close() noexcept;

    [[nodiscard]] HANDLE handle() const noexcept { return m_pipe.get(); }

private:
    PipeConnection(
        wil::unique_hfile pipe,
        wil::unique_event_nothrow closed,
        wil::unique_event_nothrow read_done,
        wil::unique_event_nothrow write_done
    ) noexcept;

    enum class Direction : std::uint8_t {
        Read,
        Write,
    };

    /// Moves all of `bytes`, waiting at most until `deadline` (GetTickCount64 milliseconds).
    [[nodiscard]] Status
    transfer(Direction direction, std::span<std::byte> bytes, std::uint64_t deadline);

    wil::unique_hfile m_pipe;
    wil::unique_event_nothrow m_closed; ///< Manual reset; set by close().
    wil::unique_event_nothrow m_read_done;
    wil::unique_event_nothrow m_write_done;
    std::mutex m_send_mutex; ///< Keeps one message's bytes together; guards m_outgoing.
    std::vector<std::byte> m_outgoing;
};

/// The window's end, before the agent has connected.
class PipeServer {
public:
    /// Creates the pipe `\\.\pipe\<name>`; fails if it already exists.
    [[nodiscard]] static Result<PipeServer> create(const std::wstring& name, PipeAccess access);

    /// Waits for the client, until `timeout` passes or `cancel` (may be null) is set. Call once.
    [[nodiscard]] Result<std::unique_ptr<PipeConnection>>
    accept(std::chrono::milliseconds timeout, HANDLE cancel = nullptr);

private:
    explicit PipeServer(wil::unique_hfile pipe) noexcept : m_pipe{std::move(pipe)} {}

    wil::unique_hfile m_pipe;
};

/// The agent's end of the pipe `\\.\pipe\<name>`.
[[nodiscard]] Result<std::unique_ptr<PipeConnection>> connect_pipe(const std::wstring& name);

/// "Viewport.Agent." and 128 random bits in hexadecimal.
[[nodiscard]] Result<std::wstring> random_pipe_name();

} // namespace viewport::host::ipc

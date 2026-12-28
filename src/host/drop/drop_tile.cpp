#include "host/drop/drop_tile.hpp"

#include <windows.h>

#include <sddl.h>

#include <wil/resource.h>
#include <wil/token_helpers.h>

#include <array>
#include <cstddef>
#include <exception>
#include <filesystem>
#include <format>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "common/error.hpp"
#include "common/log.hpp"
#include "host/drop/app_identity.hpp"
#include "host/drop/dropped_paths.hpp"
#include "host/drop/host_messages.hpp"
#include "host/drop/shell_user.hpp"
#include "host/drop/tile_messages.hpp"
#include "host/ipc/identity.hpp"
#include "host/ipc/process_job.hpp"

namespace viewport::host::drop {

namespace {

[[nodiscard]] bool elevated() noexcept {
    TOKEN_ELEVATION elevation{};
    DWORD size = 0;
    return GetTokenInformation(
               GetCurrentProcessToken(), TokenElevation, &elevation, sizeof(elevation), &size
           ) != FALSE
           && elevation.TokenIsElevated != 0;
}

/// The SID, as text, of the account in `token`; empty if it cannot be read.
[[nodiscard]] std::wstring sid_of(HANDLE token) {
    wil::unique_tokeninfo_ptr<TOKEN_USER> user;
    wil::unique_hlocal_string text;
    if (FAILED(wil::get_token_information_nothrow(user, token))
        || ConvertSidToStringSidW(user->User.Sid, &text) == FALSE) {
        return {};
    }
    return text.get();
}

/// A one-instance pipe the user `sid` may write to.
[[nodiscard]] Result<wil::unique_hfile>
create_pipe(const std::wstring& name, const std::wstring& sid) {
    const std::wstring allowed = std::format(L"D:P(A;;GA;;;SY)(A;;GA;;;BA)(A;;GRGW;;;{})", sid);
    wil::unique_hlocal_security_descriptor descriptor;
    if (ConvertStringSecurityDescriptorToSecurityDescriptorW(
            allowed.c_str(), SDDL_REVISION_1, &descriptor, nullptr
        )
        == FALSE) {
        return std::unexpected{last_win32_error("drop tile pipe security")};
    }
    SECURITY_ATTRIBUTES attributes{
        .nLength = sizeof(SECURITY_ATTRIBUTES),
        .lpSecurityDescriptor = descriptor.get(),
        .bInheritHandle = FALSE,
    };
    constexpr DWORD k_buffer = 64U * 1024U;
    wil::unique_hfile pipe{CreateNamedPipeW(
        name.c_str(),
        PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
        PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_REJECT_REMOTE_CLIENTS,
        1,
        k_buffer,
        k_buffer,
        0,
        &attributes
    )};
    if (!pipe) {
        return std::unexpected{last_win32_error("drop tile pipe")};
    }
    return pipe;
}

/// Longest wait for the tile to take what it is told: a hung one must not hold up the sending.
constexpr DWORD k_report_wait_ms = 500;
/// Rows of the log are asked for, so the tile is reading; there can be many.
constexpr DWORD k_rows_wait_ms = 5000;
/// What was kept goes to a tile that may still be making its window.
constexpr DWORD k_restore_wait_ms = 10'000;

[[nodiscard]] std::uint64_t now() noexcept {
    FILETIME time{};
    GetSystemTimeAsFileTime(&time);
    return (std::uint64_t{time.dwHighDateTime} << 32U) | time.dwLowDateTime;
}

/// Starts the program suspended, as `user` if this process is elevated.
[[nodiscard]] Result<wil::unique_process_information>
start(const std::filesystem::path& program, const std::wstring& arguments, HANDLE user) {
    std::wstring command = std::format(L"\"{}\" {}", program.native(), arguments);
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    wil::unique_process_information process;
    const BOOL started = elevated() ? CreateProcessWithTokenW(
                                          user,
                                          0,
                                          program.c_str(),
                                          command.data(),
                                          CREATE_SUSPENDED,
                                          nullptr,
                                          nullptr,
                                          &startup,
                                          &process
                                      )
                                    : CreateProcessW(
                                          program.c_str(),
                                          command.data(),
                                          nullptr,
                                          nullptr,
                                          FALSE,
                                          CREATE_SUSPENDED,
                                          nullptr,
                                          nullptr,
                                          &startup,
                                          &process
                                      );
    if (started == FALSE) {
        return std::unexpected{last_win32_error("starting the drop tile")};
    }
    return process;
}

/// Waits for an overlapped operation; false if stopped or it failed (other than "more data").
[[nodiscard]] bool finish(
    HANDLE pipe, OVERLAPPED& operation, HANDLE stop, BOOL done_at_once, DWORD& size, bool& more
) {
    DWORD error = done_at_once != FALSE ? ERROR_SUCCESS : GetLastError();
    if (error == ERROR_PIPE_CONNECTED) {
        return true;
    }
    if (error == ERROR_IO_PENDING) {
        const std::array events{stop, operation.hEvent};
        if (WaitForMultipleObjects(2, events.data(), FALSE, INFINITE) != WAIT_OBJECT_0 + 1) {
            CancelIoEx(pipe, &operation);
            GetOverlappedResult(pipe, &operation, &size, TRUE);
            return false;
        }
    }
    error = GetOverlappedResult(pipe, &operation, &size, TRUE) != FALSE ? ERROR_SUCCESS
                                                                        : GetLastError();
    more = error == ERROR_MORE_DATA;
    return error == ERROR_SUCCESS || more;
}

} // namespace

void DropTile::listen(HANDLE pipe, DWORD tile) {
    const wil::unique_event_nothrow done{CreateEventW(nullptr, TRUE, FALSE, nullptr)};
    if (!done) {
        return;
    }
    OVERLAPPED operation{};
    operation.hEvent = done.get();
    DWORD size = 0;
    bool more = false;
    const BOOL connected = ConnectNamedPipe(pipe, &operation);
    if (!finish(pipe, operation, m_stop.get(), connected, size, more)) {
        return;
    }
    // The paths are only believed from the program started here.
    ULONG client = 0;
    if (GetNamedPipeClientProcessId(pipe, &client) == FALSE || client != tile) {
        return;
    }
    {
        // One lock for both: a status sent meanwhile must come after what was kept.
        const std::scoped_lock lock{m_report_mutex};
        m_report_to = pipe;
        Restore kept = m_outbox.state();
        kept.front = m_front;
        write_locked(write_restore(kept), k_restore_wait_ms);
    }
    std::vector<wchar_t> part(std::size_t{32} * 1024U);
    std::wstring message;
    while (true) {
        operation = {};
        operation.hEvent = done.get();
        const BOOL read = ReadFile(
            pipe,
            part.data(),
            static_cast<DWORD>(part.size() * sizeof(wchar_t)),
            nullptr,
            &operation
        );
        if (!finish(pipe, operation, m_stop.get(), read, size, more)) {
            return;
        }
        message.append(part.data(), size / sizeof(wchar_t));
        if (message.size() > k_max_dropped_characters + k_request_header) {
            return;
        }
        if (!more) {
            take(message);
            message.clear();
        }
    }
}

void DropTile::take(std::wstring_view message) {
    Request request = read_request(message);
    if (request.cancel && m_cancelled) {
        m_cancelled(request.cancel->ticket);
    } else if (request.log) {
        answer(*request.log);
    } else if (request.list) {
        m_outbox.keep(std::move(request.list->paths));
    } else if (request.send) {
        const std::uint32_t ticket = request.send->ticket;
        m_log.begin(ticket, request.send->paths, now());
        m_outbox.begin(*request.send);
        if (!m_dropped(ticket, std::move(request.send->paths))) {
            report({.ticket = ticket, .state = TileState::Failed});
        }
    }
}

void DropTile::answer(const LogRequest& request) {
    const LogKey folder{.sending = request.sending, .node = request.node};
    const bool top = folder.sending == 0;
    write(
        write_rows({.folder = folder, .rows = top ? m_log.top() : m_log.children(folder)}),
        k_rows_wait_ms
    );
}

void DropTile::listed(std::uint32_t ticket, std::span<const protocol::OfferedFile> files) {
    m_log.listed(ticket, files);
}

void DropTile::report(const TileStatus& status) noexcept {
    m_log.set_state(status.ticket, status.state);
    m_outbox.update(status);
    write(write_status(status), k_report_wait_ms);
}

void DropTile::cancel_all() {
    if (!m_cancelled) {
        return;
    }
    const Restore kept = m_outbox.state();
    for (const PendingSend& pending : kept.sendings) {
        m_cancelled(pending.ticket);
    }
}

void DropTile::end_sendings() noexcept try {
    const Restore kept = m_outbox.state();
    for (const PendingSend& pending : kept.sendings) {
        report({.ticket = pending.ticket, .state = TileState::Failed});
    }
} catch (const std::exception& failure) {
    log::warning("sendings not marked as failed: {}", failure.what()); // e.g. out of memory
}

void DropTile::write(std::span<const std::byte> message, DWORD wait_ms) noexcept {
    const std::scoped_lock lock{m_report_mutex};
    write_locked(message, wait_ms);
}

void DropTile::write_locked(std::span<const std::byte> message, DWORD wait_ms) noexcept {
    const wil::unique_event_nothrow done{CreateEventW(nullptr, TRUE, FALSE, nullptr)};
    if (m_report_to == nullptr || !done) {
        return;
    }
    OVERLAPPED operation{};
    operation.hEvent = done.get();
    DWORD written = 0;
    const auto size = static_cast<DWORD>(message.size());
    if (WriteFile(m_report_to, message.data(), size, nullptr, &operation) == FALSE) {
        if (GetLastError() != ERROR_IO_PENDING) {
            return;
        }
        if (WaitForSingleObject(done.get(), wait_ms) != WAIT_OBJECT_0) {
            CancelIoEx(m_report_to, &operation);
        }
    }
    GetOverlappedResult(m_report_to, &operation, &written, TRUE);
}

Status DropTile::show(bool own_icon) {
    const std::scoped_lock lock{m_mutex};
    if (m_thread.joinable()) {
        if (!running()) { // closed by its user
            m_own_icon = own_icon;
            return {};
        }
        if (own_icon == m_own_icon) {
            return {};
        }
        end();
    }
    return start_tile(own_icon, false);
}

Status DropTile::open() {
    const std::scoped_lock lock{m_mutex};
    if (m_thread.joinable() && running()) {
        AllowSetForegroundWindow(GetProcessId(m_process.get()));
        write(write_front(), k_report_wait_ms);
        return {};
    }
    end();
    return start_tile(m_own_icon, true);
}

bool DropTile::running() const noexcept {
    return m_process && WaitForSingleObject(m_process.get(), 0) == WAIT_TIMEOUT;
}

Status DropTile::start_tile(bool own_icon, bool front) {
    const auto user = shell_user_token();
    const std::wstring sid = user ? sid_of(user.get()) : std::wstring{};
    const auto random = ipc::random_hex(16);
    if (sid.empty() || !random) {
        return make_unexpected(ErrorKind::Unsupported, "there is no user's desktop for the tile");
    }
    const std::wstring name = LR"(\\.\pipe\Viewport.Drop.)" + *random;
    auto pipe = create_pipe(name, sid);
    if (!pipe) {
        return std::unexpected{std::move(pipe.error())};
    }
    auto job = ipc::kill_on_close_job();
    if (!job) {
        return std::unexpected{std::move(job.error())};
    }
    const std::wstring arguments =
        own_icon ? std::format(L"{} {}", name, k_own_icon_argument) : name;
    auto process = start(m_program, arguments, user.get());
    if (!process) {
        return std::unexpected{std::move(process.error())};
    }
    if (AssignProcessToJobObject(job->get(), process->hProcess) == FALSE
        || !m_stop.try_create(wil::EventOptions::ManualReset, nullptr)) {
        const Error error = last_win32_error("holding the drop tile");
        TerminateProcess(process->hProcess, 1);
        return std::unexpected{error};
    }
    if (front) {
        AllowSetForegroundWindow(process->dwProcessId);
    }
    m_own_icon = own_icon;
    m_front = front;
    m_pipe = std::move(*pipe);
    m_job = std::move(*job);
    m_thread = std::thread{&DropTile::listen, this, m_pipe.get(), process->dwProcessId};
    ResumeThread(process->hThread);
    m_process.reset(process->hProcess);
    process->hProcess = nullptr; // m_process closes it now
    return {};
}

void DropTile::hide() noexcept {
    const std::scoped_lock lock{m_mutex};
    end();
}

void DropTile::end() noexcept {
    if (!m_thread.joinable()) {
        return;
    }
    m_stop.SetEvent();
    m_thread.join();
    m_job.reset();
    m_process.reset();
    const std::scoped_lock lock{m_report_mutex};
    m_report_to = nullptr;
    m_pipe.reset();
}

} // namespace viewport::host::drop

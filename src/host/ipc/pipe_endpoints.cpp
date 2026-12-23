// Creating, accepting and opening the agent pipe.

#include "host/ipc/pipe.hpp"

#include <windows.h>

#include <sddl.h>

#include <wil/resource.h>

#include <array>
#include <chrono>
#include <cstddef>
#include <format>
#include <memory>
#include <string>
#include <utility>

#include "common/error.hpp"
#include "host/ipc/identity.hpp"

namespace viewport::host::ipc {

namespace {

constexpr DWORD k_buffer_bytes = 1024 * 1024;

[[nodiscard]] std::wstring pipe_path(const std::wstring& name) {
    return LR"(\\.\pipe\)" + name;
}

/// A protected DACL (nothing inherited) granting full access to exactly those allowed.
[[nodiscard]] Result<std::wstring> security_text(PipeAccess access) {
    std::wstring text = L"D:P(A;;GA;;;SY)(A;;GA;;;BA)";
    if (access == PipeAccess::CurrentUser) {
        const auto sid = current_user_sid();
        if (!sid) {
            return std::unexpected{sid.error()};
        }
        text += std::format(L"(A;;GA;;;{})", *sid);
    }
    return text;
}

} // namespace

Result<PipeServer> PipeServer::create(const std::wstring& name, PipeAccess access) {
    const auto text = security_text(access);
    if (!text) {
        return std::unexpected{text.error()};
    }
    wil::unique_hlocal_security_descriptor descriptor;
    if (ConvertStringSecurityDescriptorToSecurityDescriptorW(
            text->c_str(), SDDL_REVISION_1, &descriptor, nullptr
        )
        == FALSE) {
        return std::unexpected{last_win32_error("building the pipe's security descriptor")};
    }
    SECURITY_ATTRIBUTES attributes{
        .nLength = sizeof(SECURITY_ATTRIBUTES),
        .lpSecurityDescriptor = descriptor.get(),
        .bInheritHandle = FALSE,
    };
    wil::unique_hfile pipe{CreateNamedPipeW(
        pipe_path(name).c_str(),
        static_cast<DWORD>(PIPE_ACCESS_DUPLEX) | static_cast<DWORD>(FILE_FLAG_OVERLAPPED)
            | static_cast<DWORD>(FILE_FLAG_FIRST_PIPE_INSTANCE),
        static_cast<DWORD>(PIPE_TYPE_BYTE) | static_cast<DWORD>(PIPE_READMODE_BYTE)
            | static_cast<DWORD>(PIPE_WAIT) | static_cast<DWORD>(PIPE_REJECT_REMOTE_CLIENTS),
        1,
        k_buffer_bytes,
        k_buffer_bytes,
        0,
        &attributes
    )};
    if (!pipe) {
        return std::unexpected{last_win32_error("CreateNamedPipe")};
    }
    return PipeServer{std::move(pipe)};
}

Result<std::unique_ptr<PipeConnection>>
PipeServer::accept(std::chrono::milliseconds timeout, HANDLE cancel) {
    wil::unique_event_nothrow connected;
    if (const HRESULT result = connected.create(wil::EventOptions::ManualReset); FAILED(result)) {
        return std::unexpected{hresult_error("CreateEvent", result)};
    }
    OVERLAPPED overlapped{};
    overlapped.hEvent = connected.get();
    if (ConnectNamedPipe(m_pipe.get(), &overlapped) == FALSE) {
        const DWORD error = GetLastError();
        if (error == ERROR_PIPE_CONNECTED) {
            return PipeConnection::adopt(std::move(m_pipe)); // connected before we asked
        }
        if (error != ERROR_IO_PENDING) {
            return std::unexpected{win32_error("ConnectNamedPipe", error)};
        }
    }

    const std::array<HANDLE, 2> handles{connected.get(), cancel};
    const DWORD waited = WaitForMultipleObjects(
        cancel == nullptr ? 1U : 2U, handles.data(), FALSE, static_cast<DWORD>(timeout.count())
    );
    if (waited != WAIT_OBJECT_0) {
        CancelIoEx(m_pipe.get(), &overlapped);
    }
    DWORD unused = 0;
    const BOOL succeeded = GetOverlappedResult(m_pipe.get(), &overlapped, &unused, TRUE);
    const DWORD error = succeeded == FALSE ? GetLastError() : ERROR_SUCCESS;
    if (waited == WAIT_TIMEOUT) {
        return make_unexpected(ErrorKind::Timeout, "the agent did not connect in time");
    }
    if (waited != WAIT_OBJECT_0) {
        return make_unexpected(ErrorKind::Closed, "stopped waiting for the agent");
    }
    if (succeeded == FALSE) {
        return std::unexpected{win32_error("ConnectNamedPipe", error)};
    }
    return PipeConnection::adopt(std::move(m_pipe));
}

Result<std::unique_ptr<PipeConnection>> connect_pipe(const std::wstring& name) {
    wil::unique_hfile pipe{CreateFileW(
        pipe_path(name).c_str(),
        static_cast<DWORD>(GENERIC_READ) | static_cast<DWORD>(GENERIC_WRITE),
        0,
        nullptr,
        OPEN_EXISTING,
        static_cast<DWORD>(FILE_FLAG_OVERLAPPED) | static_cast<DWORD>(SECURITY_SQOS_PRESENT)
            | static_cast<DWORD>(SECURITY_IDENTIFICATION),
        nullptr
    )};
    if (!pipe) {
        return std::unexpected{last_win32_error("opening the agent pipe")};
    }
    return PipeConnection::adopt(std::move(pipe));
}

Result<std::wstring> random_pipe_name() {
    const auto suffix = random_hex(16);
    if (!suffix) {
        return std::unexpected{suffix.error()};
    }
    return L"Viewport.Agent." + *suffix;
}

} // namespace viewport::host::ipc

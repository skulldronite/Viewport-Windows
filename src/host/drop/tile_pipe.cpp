#include "host/drop/tile_pipe.hpp"

#include <windows.h>

#include <wil/resource.h>

#include <array>
#include <exception>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "common/log.hpp"
#include "host/drop/tile_messages.hpp"

namespace viewport::host::drop {

namespace {

/// Longest wait for the host window to take a request.
constexpr DWORD k_send_wait_ms = 5000;

} // namespace

HostPipe::~HostPipe() {
    if (m_thread.joinable()) {
        m_stop.SetEvent();
        m_thread.join();
    }
}

bool HostPipe::open(const wchar_t* name) {
    // The server may learn who connected, but not act as this process. Overlapped: a request
    // must be able to go out while a read waits.
    m_pipe.reset(CreateFileW(
        name,
        GENERIC_READ | GENERIC_WRITE,
        0,
        nullptr,
        OPEN_EXISTING,
        FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION,
        nullptr
    ));
    DWORD mode = PIPE_READMODE_MESSAGE;
    return m_pipe.is_valid()
           && SetNamedPipeHandleState(m_pipe.get(), &mode, nullptr, nullptr) != FALSE
           && m_stop.try_create(wil::EventOptions::ManualReset, nullptr);
}

void HostPipe::listen(HWND window, UINT message) {
    m_thread = std::thread{&HostPipe::run, this, window, message};
}

bool HostPipe::send(const std::wstring& request) noexcept {
    const wil::unique_event_nothrow done{CreateEventW(nullptr, TRUE, FALSE, nullptr)};
    if (!done || request.empty()) {
        return false;
    }
    OVERLAPPED operation{};
    operation.hEvent = done.get();
    const auto bytes = static_cast<DWORD>(request.size() * sizeof(wchar_t));
    if (WriteFile(m_pipe.get(), request.data(), bytes, nullptr, &operation) == FALSE) {
        if (GetLastError() != ERROR_IO_PENDING) {
            return false;
        }
        if (WaitForSingleObject(done.get(), k_send_wait_ms) != WAIT_OBJECT_0) {
            CancelIoEx(m_pipe.get(), &operation);
        }
    }
    DWORD written = 0;
    return GetOverlappedResult(m_pipe.get(), &operation, &written, TRUE) != FALSE
           && written == bytes;
}

std::vector<TileStatus> HostPipe::take() {
    const std::scoped_lock lock{m_mutex};
    return std::exchange(m_statuses, {});
}

void HostPipe::run(HWND window, UINT message) try {
    const wil::unique_event_nothrow done{CreateEventW(nullptr, TRUE, FALSE, nullptr)};
    if (!done) {
        return;
    }
    while (true) {
        TileStatus status;
        OVERLAPPED operation{};
        operation.hEvent = done.get();
        DWORD size = 0;
        if (ReadFile(m_pipe.get(), &status, sizeof(status), nullptr, &operation) == FALSE) {
            if (GetLastError() != ERROR_IO_PENDING) {
                return; // the host window has closed its end
            }
            const std::array events{m_stop.get(), done.get()};
            if (WaitForMultipleObjects(2, events.data(), FALSE, INFINITE) != WAIT_OBJECT_0 + 1) {
                CancelIoEx(m_pipe.get(), &operation);
                GetOverlappedResult(m_pipe.get(), &operation, &size, TRUE);
                return;
            }
        }
        if (GetOverlappedResult(m_pipe.get(), &operation, &size, TRUE) == FALSE
            || size != sizeof(status)) {
            return;
        }
        bool tell = false;
        {
            const std::scoped_lock lock{m_mutex};
            tell = m_statuses.empty(); // else a message is on its way already
            m_statuses.push_back(status);
        }
        if (tell) {
            PostMessageW(window, message, 0, 0);
        }
    }
} catch (const std::exception& failure) {
    log::warning("hearing from the host window ended: {}", failure.what());
}

} // namespace viewport::host::drop

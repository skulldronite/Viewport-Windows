#include "host/ipc/pipe.hpp"

#include <windows.h>

#include <wil/resource.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <mutex>
#include <span>
#include <utility>
#include <vector>

#include "common/byte_io.hpp"
#include "common/error.hpp"
#include "host/ipc/agent_messages.hpp"

namespace viewport::host::ipc {

namespace {

constexpr std::size_t k_length_size = sizeof(std::uint32_t);
constexpr auto k_no_deadline = std::numeric_limits<std::uint64_t>::max();

[[nodiscard]] std::unexpected<Error> closed_error() {
    return make_unexpected(ErrorKind::Closed, "the agent pipe is closed");
}

[[nodiscard]] std::unexpected<Error> transfer_error(DWORD code) {
    if (code == ERROR_BROKEN_PIPE || code == ERROR_NO_DATA || code == ERROR_PIPE_NOT_CONNECTED
        || code == ERROR_OPERATION_ABORTED) {
        return closed_error();
    }
    return std::unexpected{win32_error("agent pipe I/O", code)};
}

[[nodiscard]] DWORD wait_milliseconds(std::uint64_t deadline) noexcept {
    if (deadline == k_no_deadline) {
        return INFINITE;
    }
    const std::uint64_t now = GetTickCount64();
    return deadline > now ? static_cast<DWORD>(deadline - now) : 0U;
}

} // namespace

PipeConnection::PipeConnection(
    wil::unique_hfile pipe,
    wil::unique_event_nothrow closed,
    wil::unique_event_nothrow read_done,
    wil::unique_event_nothrow write_done
) noexcept
    : m_pipe{std::move(pipe)},
      m_closed{std::move(closed)},
      m_read_done{std::move(read_done)},
      m_write_done{std::move(write_done)} {}

Result<std::unique_ptr<PipeConnection>> PipeConnection::adopt(wil::unique_hfile pipe) {
    wil::unique_event_nothrow closed;
    wil::unique_event_nothrow read_done;
    wil::unique_event_nothrow write_done;
    for (auto* const event :
         {std::addressof(closed), std::addressof(read_done), std::addressof(write_done)}) {
        if (const HRESULT result = event->create(wil::EventOptions::ManualReset); FAILED(result)) {
            return std::unexpected{hresult_error("CreateEvent", result)};
        }
    }
    // Private constructor, so std::make_unique cannot be used.
    return std::unique_ptr<PipeConnection>{new PipeConnection{
        std::move(pipe), std::move(closed), std::move(read_done), std::move(write_done)
    }};
}

Status
PipeConnection::transfer(Direction direction, std::span<std::byte> bytes, std::uint64_t deadline) {
    auto* const done = direction == Direction::Read ? m_read_done.get() : m_write_done.get();
    while (!bytes.empty()) {
        if (m_closed.is_signaled()) {
            return closed_error();
        }
        OVERLAPPED overlapped{};
        overlapped.hEvent = done;
        const auto size = static_cast<DWORD>(bytes.size());
        const BOOL finished =
            direction == Direction::Read
                ? ReadFile(m_pipe.get(), bytes.data(), size, nullptr, &overlapped)
                : WriteFile(m_pipe.get(), bytes.data(), size, nullptr, &overlapped);
        if (finished == FALSE && GetLastError() != ERROR_IO_PENDING) {
            return transfer_error(GetLastError());
        }

        const std::array<HANDLE, 2> handles{done, m_closed.get()};
        const DWORD waited = WaitForMultipleObjects(
            static_cast<DWORD>(handles.size()), handles.data(), FALSE, wait_milliseconds(deadline)
        );
        if (waited != WAIT_OBJECT_0) {
            CancelIoEx(m_pipe.get(), &overlapped);
        }
        // Waits for the cancellation too: the kernel must be done with `overlapped`.
        DWORD moved = 0;
        const BOOL succeeded = GetOverlappedResult(m_pipe.get(), &overlapped, &moved, TRUE);
        const DWORD error = succeeded == FALSE ? GetLastError() : ERROR_SUCCESS;
        if (waited == WAIT_TIMEOUT) {
            return make_unexpected(ErrorKind::Timeout, "the agent pipe is stuck");
        }
        if (succeeded == FALSE) {
            return transfer_error(error);
        }
        if (moved == 0) {
            return closed_error();
        }
        bytes = bytes.subspan(moved);
    }
    return {};
}

Status PipeConnection::send(std::span<const std::byte> message) {
    if (message.empty() || message.size() > k_max_message_size) {
        return make_unexpected(ErrorKind::InvalidArgument, "bad agent message size");
    }
    const std::scoped_lock lock{m_send_mutex};
    ByteWriter length{k_length_size};
    length.write(static_cast<std::uint32_t>(message.size()));
    // One write for both, so the reader is woken once; the buffer is reused between sends.
    m_outgoing.clear();
    m_outgoing.reserve(k_length_size + message.size());
    m_outgoing.append_range(length.view());
    m_outgoing.append_range(message);
    auto sent = transfer(Direction::Write, m_outgoing, GetTickCount64() + k_send_timeout.count());
    if (!sent) {
        close();
    }
    return sent;
}

Status PipeConnection::receive(std::vector<std::byte>& message) {
    std::array<std::byte, k_length_size> header{};
    if (auto read = transfer(Direction::Read, header, k_no_deadline); !read) {
        close();
        return read;
    }
    const std::uint32_t size = ByteReader{header}.read<std::uint32_t>().value_or(0);
    if (size == 0 || size > k_max_message_size) {
        close();
        return make_unexpected(ErrorKind::Protocol, "bad agent message length");
    }
    message.resize(size);
    auto read = transfer(Direction::Read, message, k_no_deadline);
    if (!read) {
        close();
    }
    return read;
}

void PipeConnection::close() noexcept {
    m_closed.SetEvent();
}

} // namespace viewport::host::ipc

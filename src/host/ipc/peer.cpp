#include "host/ipc/peer.hpp"

#include <windows.h>

#include <wil/resource.h>

#include <array>
#include <filesystem>
#include <string_view>
#include <system_error>

#include "common/error.hpp"
#include "host/ipc/pipe.hpp"

namespace viewport::host::ipc {

Result<std::filesystem::path> process_image(DWORD process_id) {
    const wil::unique_process_handle process{
        OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process_id)
    };
    if (!process) {
        return std::unexpected{last_win32_error("opening the peer process")};
    }
    std::array<wchar_t, 32'768> buffer{}; // the long-path maximum
    auto length = static_cast<DWORD>(buffer.size());
    if (QueryFullProcessImageNameW(process.get(), 0, buffer.data(), &length) == FALSE) {
        return std::unexpected{last_win32_error("reading the peer's path")};
    }
    return std::filesystem::path{std::wstring_view{buffer.data(), length}};
}

Status verify_peer(const PipeConnection& connection, PeerRole peer, const PeerRule& rule) {
    if (!rule.process_id && !rule.image) {
        return make_unexpected(ErrorKind::InvalidArgument, "nothing to check the peer against");
    }
    ULONG process_id = 0;
    const BOOL known = peer == PeerRole::Client
                           ? GetNamedPipeClientProcessId(connection.handle(), &process_id)
                           : GetNamedPipeServerProcessId(connection.handle(), &process_id);
    if (known == FALSE) {
        return std::unexpected{last_win32_error("identifying the pipe peer")};
    }
    if (rule.process_id && *rule.process_id != process_id) {
        return make_unexpected(ErrorKind::Authentication, "the pipe peer is another process");
    }
    if (rule.image) {
        const auto image = process_image(process_id);
        if (!image) {
            return std::unexpected{image.error()};
        }
        std::error_code error;
        if (!std::filesystem::equivalent(*image, *rule.image, error) || error) {
            return make_unexpected(ErrorKind::Authentication, "the pipe peer is another program");
        }
    }
    return {};
}

} // namespace viewport::host::ipc

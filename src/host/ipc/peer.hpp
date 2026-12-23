// Checking who is at the other end of the agent pipe before believing anything it says.

#pragma once

#include <windows.h>

#include <cstdint>
#include <filesystem>
#include <optional>

#include "common/error.hpp"
#include "host/ipc/pipe.hpp"

namespace viewport::host::ipc {

/// Which end of the pipe the peer holds.
enum class PeerRole : std::uint8_t {
    Client,
    Server,
};

/// What the peer must be. Every given field must match, and at least one must be given.
struct PeerRule {
    std::optional<DWORD> process_id;
    std::optional<std::filesystem::path> image; ///< The exe it runs from.
};

/// The full path of the exe a process runs from.
[[nodiscard]] Result<std::filesystem::path> process_image(DWORD process_id);

/// Succeeds only if the process at the other end satisfies `rule`; otherwise
/// ErrorKind::Authentication (or the failure that prevented the check).
[[nodiscard]] Status
verify_peer(const PipeConnection& connection, PeerRole peer, const PeerRule& rule);

} // namespace viewport::host::ipc

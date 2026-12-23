// Small identity helpers shared by the window, the service and the agent.

#pragma once

#include <windows.h>

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

#include "common/error.hpp"

namespace viewport::host::ipc {

/// `bytes` (at most 32) random bytes from the system, as lower-case hex.
[[nodiscard]] Result<std::wstring> random_hex(std::size_t bytes);

/// The SID of the user this process runs as, in its "S-1-..." text form.
[[nodiscard]] Result<std::wstring> current_user_sid();

/// A process ID written as decimal digits; std::nullopt for anything else, and for 0.
[[nodiscard]] std::optional<DWORD> parse_process_id(std::wstring_view text);

} // namespace viewport::host::ipc

// Creating, starting and removing the temporary service (needs Administrators).

#pragma once

#include <span>
#include <string>

#include "common/error.hpp"

namespace viewport::host::service {

inline constexpr const wchar_t* k_service_name = L"ViewportHostService";

/// Stops the service, waits for its process to end and deletes it. Succeeds if there is none.
[[nodiscard]] Status remove_service(const std::wstring& name);

/// Creates a demand-start LocalSystem service and starts it with `arguments`. A service that
/// cannot be started is deleted again.
[[nodiscard]] Status install_and_start(
    const std::wstring& name,
    const std::wstring& command_line,
    std::span<const std::wstring> arguments
);

} // namespace viewport::host::service

// Creating, starting and removing the temporary service (needs Administrators).

#pragma once

#include <windows.h>

#include <span>
#include <string>

#include "common/error.hpp"

namespace viewport::host::service {

inline constexpr const wchar_t* k_service_name = L"ViewportHostService";

/// The service's own control code asking it to send Ctrl+Alt+Del.
inline constexpr DWORD k_secure_attention_control = 128;

/// Sends a control code of the service's own to the running service.
[[nodiscard]] Status send_control(const std::wstring& name, DWORD control);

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

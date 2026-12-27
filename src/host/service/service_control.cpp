#include "host/service/service_control.hpp"

#include <windows.h>

#include <wil/resource.h>

#include <algorithm>
#include <iterator>
#include <span>
#include <string>
#include <vector>

#include "common/error.hpp"

namespace viewport::host::service {

namespace {

constexpr DWORD k_poll_ms = 100;
constexpr int k_polls = 100; ///< Ten seconds in all.
constexpr DWORD k_exit_wait_ms = 5'000;

[[nodiscard]] Result<wil::unique_schandle> open_manager(DWORD access) {
    wil::unique_schandle manager{OpenSCManagerW(nullptr, nullptr, access)};
    if (!manager) {
        return std::unexpected{last_win32_error("opening the service manager")};
    }
    return manager;
}

[[nodiscard]] Result<SERVICE_STATUS_PROCESS> query(SC_HANDLE service) {
    SERVICE_STATUS_PROCESS status{};
    DWORD needed = 0;
    if (QueryServiceStatusEx(
            service,
            SC_STATUS_PROCESS_INFO,
            // The API takes the structure as bytes.
            // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
            reinterpret_cast<LPBYTE>(&status),
            sizeof(status),
            &needed
        )
        == FALSE) {
        return std::unexpected{last_win32_error("asking about the service")};
    }
    return status;
}

/// Asks a running service to stop and waits until it and its process have gone.
[[nodiscard]] Status stop(SC_HANDLE service) {
    const auto before = query(service);
    if (!before) {
        return std::unexpected{before.error()};
    }
    if (before->dwCurrentState == SERVICE_STOPPED) {
        return {};
    }
    const wil::unique_process_handle process{
        before->dwProcessId == 0 ? nullptr : OpenProcess(SYNCHRONIZE, FALSE, before->dwProcessId)
    };
    SERVICE_STATUS unused{};
    if (ControlService(service, SERVICE_CONTROL_STOP, &unused) == FALSE
        && GetLastError() != ERROR_SERVICE_NOT_ACTIVE) {
        return std::unexpected{last_win32_error("stopping the service")};
    }
    for (int poll = 0; poll < k_polls; ++poll) {
        const auto now = query(service);
        if (!now) {
            return std::unexpected{now.error()};
        }
        if (now->dwCurrentState == SERVICE_STOPPED) {
            if (process) {
                WaitForSingleObject(process.get(), k_exit_wait_ms);
            }
            return {};
        }
        Sleep(k_poll_ms);
    }
    return make_unexpected(ErrorKind::Timeout, "the service did not stop");
}

} // namespace

Status send_control(const std::wstring& name, DWORD control) {
    const auto manager = open_manager(SC_MANAGER_CONNECT);
    if (!manager) {
        return std::unexpected{manager.error()};
    }
    const wil::unique_schandle service{
        OpenServiceW(manager->get(), name.c_str(), SERVICE_USER_DEFINED_CONTROL)
    };
    if (!service) {
        return std::unexpected{last_win32_error("opening the service")};
    }
    SERVICE_STATUS status{};
    if (ControlService(service.get(), control, &status) == FALSE) {
        return std::unexpected{last_win32_error("signalling the service")};
    }
    return {};
}

Status remove_service(const std::wstring& name) {
    const auto manager = open_manager(SC_MANAGER_CONNECT);
    if (!manager) {
        return std::unexpected{manager.error()};
    }
    const wil::unique_schandle service{
        OpenServiceW(manager->get(), name.c_str(), SERVICE_STOP | SERVICE_QUERY_STATUS | DELETE)
    };
    if (!service) {
        if (GetLastError() == ERROR_SERVICE_DOES_NOT_EXIST) {
            return {};
        }
        return std::unexpected{last_win32_error("opening the service")};
    }
    // Deleted even if it will not stop: it then disappears when its process ends.
    const Status stopped = stop(service.get());
    if (DeleteService(service.get()) == FALSE
        && GetLastError() != ERROR_SERVICE_MARKED_FOR_DELETE) {
        return std::unexpected{last_win32_error("deleting the service")};
    }
    return stopped;
}

Status install_and_start(
    const std::wstring& name,
    const std::wstring& command_line,
    std::span<const std::wstring> arguments
) {
    const auto manager = open_manager(SC_MANAGER_CREATE_SERVICE);
    if (!manager) {
        return std::unexpected{manager.error()};
    }
    wil::unique_schandle service;
    // A deleted service lingers while someone still has it open: give that a moment.
    for (int poll = 0; !service && poll < k_polls; ++poll) {
        service.reset(CreateServiceW(
            manager->get(),
            name.c_str(),
            L"Viewport Host (temporary)",
            SERVICE_START | SERVICE_STOP | SERVICE_QUERY_STATUS | DELETE,
            SERVICE_WIN32_OWN_PROCESS,
            SERVICE_DEMAND_START,
            SERVICE_ERROR_NORMAL,
            command_line.c_str(),
            nullptr,
            nullptr,
            nullptr,
            nullptr, // LocalSystem
            nullptr
        ));
        if (!service) {
            if (GetLastError() != ERROR_SERVICE_MARKED_FOR_DELETE) {
                return std::unexpected{last_win32_error("installing the service")};
            }
            Sleep(k_poll_ms);
        }
    }
    if (!service) {
        return make_unexpected(ErrorKind::Timeout, "the previous service is still being deleted");
    }
    std::vector<const wchar_t*> values;
    values.reserve(arguments.size());
    std::ranges::transform(arguments, std::back_inserter(values), [](const std::wstring& argument) {
        return argument.c_str();
    });
    if (StartServiceW(service.get(), static_cast<DWORD>(values.size()), values.data()) == FALSE) {
        const Error error = last_win32_error("starting the service");
        DeleteService(service.get());
        return std::unexpected{error};
    }
    return {};
}

} // namespace viewport::host::service

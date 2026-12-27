#include "host/service/service_main.hpp"

#include <windows.h>

#include <combaseapi.h>

#include <wil/resource.h>

#include <algorithm>
#include <array>
#include <exception>
#include <filesystem>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "common/error.hpp"
#include "common/log.hpp"
#include "common/version.hpp"
#include "host/broker/firewall.hpp"
#include "host/ipc/identity.hpp"
#include "host/service/agent_keeper.hpp"
#include "host/service/sas_policy.hpp"
#include "host/service/service_control.hpp"
#include "ui/controls.hpp"

namespace viewport::host::service {

namespace {

struct State {
    SERVICE_STATUS_HANDLE status = nullptr;
    wil::unique_event_nothrow stop;
    wil::unique_event_nothrow session_changed; ///< Resets itself.
};

void report(const State& state, DWORD current) noexcept {
    SERVICE_STATUS status{};
    status.dwServiceType = SERVICE_WIN32_OWN_PROCESS;
    status.dwCurrentState = current;
    if (current == SERVICE_RUNNING) {
        status.dwControlsAccepted =
            SERVICE_ACCEPT_STOP | SERVICE_ACCEPT_SHUTDOWN | SERVICE_ACCEPT_SESSIONCHANGE;
    }
    SetServiceStatus(state.status, &status);
}

/// Ctrl+Alt+Del. sas.dll is loaded from System32 only, never from beside the exe.
void send_secure_attention() noexcept {
    const wil::unique_hmodule library{
        LoadLibraryExW(L"sas.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)
    };
    if (!library) {
        return;
    }
    using SendSas = VOID(WINAPI*)(BOOL as_user);
    // GetProcAddress gives an untyped function pointer.
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    const auto send = reinterpret_cast<SendSas>(GetProcAddress(library.get(), "SendSAS"));
    if (send != nullptr) {
        send(FALSE); // FALSE: the caller is a service
    }
}

DWORD WINAPI
on_control(DWORD control, DWORD /*event_type*/, LPVOID /*event_data*/, LPVOID context) noexcept {
    const auto* const state = static_cast<const State*>(context);
    if (control == SERVICE_CONTROL_STOP || control == SERVICE_CONTROL_SHUTDOWN) {
        report(*state, SERVICE_STOP_PENDING);
        state->stop.SetEvent();
        return NO_ERROR;
    }
    if (control == SERVICE_CONTROL_SESSIONCHANGE) {
        state->session_changed.SetEvent();
        return NO_ERROR;
    }
    if (control == k_secure_attention_control) {
        send_secure_attention();
        return NO_ERROR;
    }
    return control == SERVICE_CONTROL_INTERROGATE ? NO_ERROR : ERROR_CALL_NOT_IMPLEMENTED;
}

[[nodiscard]] std::filesystem::path own_path() {
    std::array<wchar_t, MAX_PATH> buffer{};
    const DWORD length =
        GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    return std::filesystem::path{std::wstring_view{buffer.data(), length}};
}

/// Deletes the staged exe and its folder at the next restart: a running exe cannot be deleted
/// now. The next start of the host removes them sooner.
void delete_own_files_later() {
    const std::filesystem::path self = own_path();
    MoveFileExW(self.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
    MoveFileExW(self.parent_path().c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
}

/// The window is gone without tidying up: undo its changes and remove this service.
void clean_up_after_window() {
    log::warning("the host window ended unexpectedly; cleaning up");
    const auto com = wil::CoInitializeEx_failfast(COINIT_MULTITHREADED);
    if (auto removed = FirewallRule::remove_all(); !removed) {
        log::error("could not remove firewall rules: {}", removed.error().describe());
    }
    const wil::unique_schandle manager{OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT)};
    const wil::unique_schandle service{
        manager ? OpenServiceW(manager.get(), k_service_name, DELETE) : nullptr
    };
    // Only marks it: Windows removes it once this process has stopped.
    if (!service || DeleteService(service.get()) == FALSE) {
        log::error("could not delete the service: {}", last_win32_error("deleting").describe());
    }
    delete_own_files_later();
}

void restore_policy() {
    if (auto restored = restore_software_sas(system_sas_policy_keys()); !restored) {
        log::error("policy not restored: {}", restored.error().describe());
    }
}

/// Keeps the agent running until the window says stop (false) or disappears (true).
[[nodiscard]] bool
keep_agent(const State& state, const ServiceArguments& arguments, HANDLE window) {
    const std::filesystem::path self = own_path();
    AgentKeeper keeper{
        self,
        std::format(
            LR"("{}" --agent {} {})", self.native(), arguments.pipe_name, arguments.window_process
        )
    };
    while (true) {
        const DWORD timeout = keeper.update();
        std::array<HANDLE, 4> handles{
            state.stop.get(),
            window,
            state.session_changed.get(),
            keeper.agent(),
        };
        const DWORD count = keeper.agent() == nullptr ? 3U : 4U;
        const DWORD waited = WaitForMultipleObjects(count, handles.data(), FALSE, timeout);
        if (waited == WAIT_OBJECT_0) {
            return false;
        }
        if (waited == WAIT_OBJECT_0 + 1 || waited == WAIT_FAILED) {
            return true;
        }
    }
}

void serve(const State& state, const ServiceArguments& arguments) {
    const wil::unique_process_handle window{
        OpenProcess(SYNCHRONIZE, FALSE, arguments.window_process)
    };
    if (auto allowed = allow_software_sas(system_sas_policy_keys()); !allowed) {
        log::warning("Ctrl+Alt+Del will not work: {}", allowed.error().describe());
    }
    report(state, SERVICE_RUNNING);
    // The keeper, and with it the agent, is gone before anything is cleaned up.
    const bool window_lost = !window || keep_agent(state, arguments, window.get());
    restore_policy();
    if (window_lost) {
        clean_up_after_window();
    }
}

void WINAPI service_main(DWORD count, LPWSTR* values) noexcept {
    try {
        State state;
        state.status = RegisterServiceCtrlHandlerExW(k_service_name, on_control, &state);
        if (state.status == nullptr) {
            return;
        }
        report(state, SERVICE_START_PENDING);
        const std::span<const wchar_t* const> all{values, count};
        // The first value is the service's own name.
        const auto own_name = std::min<std::size_t>(1, all.size());
        const auto arguments = parse_service_arguments(all.subspan(own_name));
        if (arguments && SUCCEEDED(state.stop.create(wil::EventOptions::ManualReset))
            && SUCCEEDED(state.session_changed.create(wil::EventOptions::None))) {
            if (auto directory = log::default_log_directory()) {
                if (auto started = log::start_file_logging(*directory, L"service"); !started) {
                    log::warning("file logging unavailable: {}", started.error().describe());
                }
            }
            log::info("Viewport Host {} service starting", k_version);
            serve(state, *arguments);
            log::info("service stopped");
            log::stop_file_logging();
        }
        report(state, SERVICE_STOPPED);
    } catch (const std::exception& failure) {
        log::error("service failed: {}", failure.what());
    }
}

} // namespace

std::optional<ServiceArguments> parse_service_arguments(std::span<const wchar_t* const> arguments) {
    if (arguments.size() != 2) {
        return std::nullopt;
    }
    const auto process = ipc::parse_process_id(arguments.front());
    if (!process || std::wstring_view{arguments.back()}.empty()) {
        return std::nullopt;
    }
    return ServiceArguments{.window_process = *process, .pipe_name = arguments.back()};
}

int run_service() {
    ui::harden_process();
    std::wstring name{k_service_name};
    const std::array<SERVICE_TABLE_ENTRYW, 2> table{
        SERVICE_TABLE_ENTRYW{.lpServiceName = name.data(), .lpServiceProc = service_main},
        SERVICE_TABLE_ENTRYW{},
    };
    return StartServiceCtrlDispatcherW(table.data()) != FALSE ? 0 : 1;
}

} // namespace viewport::host::service

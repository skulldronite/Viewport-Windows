// ViewportHost entry point.
//
// The same executable runs in several roles: the window the user launches (the broker), and the
// agent the broker starts to do the desktop work. The temporary service role comes with the
// privilege model.

#include <windows.h>

#include <shellapi.h>

#include <wil/resource.h>

#include <algorithm>
#include <span>
#include <string_view>

#include "host/agent/agent_main.hpp"
#include "host/app.hpp"

// The SDK declares wWinMain with Hungarian parameter names; ours follow the project style.
// NOLINTNEXTLINE(readability-inconsistent-declaration-parameter-name)
int WINAPI wWinMain(
    _In_ HINSTANCE /*instance*/,
    _In_opt_ HINSTANCE /*previous_instance*/,
    _In_ PWSTR /*command_line*/,
    _In_ int show_command
) {
    int count = 0;
    const wil::unique_hlocal_ptr<PWSTR> command_line{CommandLineToArgvW(GetCommandLineW(), &count)};
    // Without the exe's own path.
    std::span<const wchar_t* const> arguments;
    if (command_line && count > 1) {
        arguments =
            std::span<const wchar_t* const>{command_line.get(), static_cast<std::size_t>(count)}
                .subspan(1);
    }
    if (const auto agent = viewport::host::agent::parse_agent_arguments(arguments)) {
        return viewport::host::agent::run_agent(*agent);
    }
    const bool helper = std::ranges::any_of(arguments, [](const wchar_t* argument) {
        return std::wstring_view{argument} == L"--helper";
    });
    return viewport::host::run_broker(show_command, helper);
}

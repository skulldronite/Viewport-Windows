// ViewportClient entry point.

#include <windows.h>

#include "client/app.hpp"

// The SDK declares wWinMain with Hungarian parameter names; ours follow the project style.
// NOLINTNEXTLINE(readability-inconsistent-declaration-parameter-name)
int WINAPI wWinMain(
    _In_ HINSTANCE /*instance*/,
    _In_opt_ HINSTANCE /*previous_instance*/,
    _In_ PWSTR /*command_line*/,
    _In_ int show_command
) {
    return viewport::client::run_client(show_command);
}

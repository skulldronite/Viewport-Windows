// ViewportHost entry point.
//
// The same executable will run in three roles: the GUI broker the user launches, the temporary
// service and the SYSTEM agent inside the user's session. The service and agent roles are added
// with the privilege model; for now every start is the broker.

#include <windows.h>

#include "host/app.hpp"

// The SDK declares wWinMain with Hungarian parameter names; ours follow the project style.
// NOLINTNEXTLINE(readability-inconsistent-declaration-parameter-name)
int WINAPI wWinMain(
    _In_ HINSTANCE /*instance*/,
    _In_opt_ HINSTANCE /*previous_instance*/,
    _In_ PWSTR /*command_line*/,
    _In_ int show_command
) {
    return viewport::host::run_broker(show_command);
}

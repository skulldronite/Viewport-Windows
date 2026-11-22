// ViewportHost entry point.
//
// The same executable runs in three roles: the GUI broker the user launches, the temporary
// service, and the SYSTEM agent inside the user's session. Role dispatch is added together with
// the components that implement each role.

#include <windows.h>

int WINAPI wWinMain(
    _In_ HINSTANCE /*instance*/,
    _In_opt_ HINSTANCE /*previous_instance*/,
    _In_ PWSTR /*command_line*/,
    _In_ int /*show_command*/
) {
    return 0;
}

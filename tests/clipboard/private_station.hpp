// A clipboard of the test program's own, so that what the user has copied is never touched.

#pragma once

#include <windows.h>

namespace viewport::clipboard {

/// Moves the whole program to a window station of its own, once; false if that failed. Call
/// before anything creates a window.
[[nodiscard]] inline bool use_private_clipboard() {
    static const bool k_moved = [] {
        auto* station = CreateWindowStationW(nullptr, 0, WINSTA_ALL_ACCESS, nullptr);
        if (station == nullptr || SetProcessWindowStation(station) == FALSE) {
            return false;
        }
        auto* desktop = CreateDesktopW(L"Default", nullptr, nullptr, 0, GENERIC_ALL, nullptr);
        return desktop != nullptr && SetThreadDesktop(desktop) != FALSE;
    }(); // both stay open until the process ends
    return k_moved;
}

} // namespace viewport::clipboard

#include "ui/modal.hpp"

#include <windows.h>

#include <algorithm>

namespace viewport::ui {

void center_over(HWND window, HWND owner) noexcept {
    RECT mine{};
    RECT theirs{};
    MONITORINFO monitor{};
    monitor.cbSize = sizeof(monitor);
    if (GetWindowRect(window, &mine) == FALSE || GetWindowRect(owner, &theirs) == FALSE
        || GetMonitorInfoW(MonitorFromWindow(owner, MONITOR_DEFAULTTONEAREST), &monitor) == FALSE) {
        return;
    }
    const RECT& work = monitor.rcWork;
    const LONG width = mine.right - mine.left;
    const LONG height = mine.bottom - mine.top;
    const LONG left = (theirs.left + theirs.right - width) / 2;
    const LONG top = (theirs.top + theirs.bottom - height) / 2;
    SetWindowPos(
        window,
        nullptr,
        std::clamp(left, work.left, std::max(work.left, work.right - width)),
        std::clamp(top, work.top, std::max(work.top, work.bottom - height)),
        0,
        0,
        SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE
    );
}

void run_modal(HWND owner, HWND window) noexcept {
    EnableWindow(owner, FALSE);
    ShowWindow(window, SW_SHOW);
    MSG message{};
    while (IsWindow(window) != FALSE) {
        const BOOL got = GetMessageW(&message, nullptr, 0, 0);
        if (got <= 0) {
            if (got == 0) {
                PostQuitMessage(static_cast<int>(message.wParam)); // for the outer loop
            }
            break;
        }
        if (IsDialogMessageW(window, &message) == FALSE) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }
    EnableWindow(owner, TRUE);
}

void close_modal(HWND window) noexcept {
    HWND owner = GetWindow(window, GW_OWNER);
    EnableWindow(owner, TRUE);
    // Left to itself, Windows may activate another program's window once this one goes (it did
    // after a second window had been shown over this one), dropping the owner behind it.
    if (GetActiveWindow() == window) {
        SetActiveWindow(owner);
    }
    DestroyWindow(window);
}

} // namespace viewport::ui

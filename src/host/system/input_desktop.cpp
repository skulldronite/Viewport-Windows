#include "host/system/input_desktop.hpp"

#include <windows.h>

#include <wil/resource.h>

#include <algorithm>
#include <array>
#include <utility>

namespace viewport::host {

namespace {

using DesktopName = std::array<wchar_t, 256>;

[[nodiscard]] bool name_of(HDESK desktop, DesktopName& name) noexcept {
    DWORD needed = 0;
    return GetUserObjectInformationW(
               desktop,
               UOI_NAME,
               name.data(),
               static_cast<DWORD>(name.size() * sizeof(wchar_t)),
               &needed
           )
           != FALSE;
}

} // namespace

bool follow_input_desktop() noexcept {
    wil::unique_hdesk input{OpenInputDesktop(0, FALSE, GENERIC_ALL)};
    if (!input) {
        return false;
    }
    DesktopName wanted{};
    DesktopName current{};
    if (!name_of(input.get(), wanted)) {
        return false;
    }
    if (name_of(GetThreadDesktop(GetCurrentThreadId()), current)
        && std::ranges::equal(wanted, current)) {
        return false;
    }
    if (SetThreadDesktop(input.get()) == FALSE) {
        return false;
    }
    // The desktop in use stays open; the one left before is closed here.
    thread_local wil::unique_hdesk held;
    held = std::move(input);
    return true;
}

} // namespace viewport::host

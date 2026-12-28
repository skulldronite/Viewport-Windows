#include "host/drop/shell_user.hpp"

#include <windows.h>

#include <wil/resource.h>

#include <memory>

namespace viewport::host::drop {

wil::unique_handle shell_user_token() noexcept {
    DWORD process_id = 0;
    if (GetWindowThreadProcessId(GetShellWindow(), &process_id) == 0) {
        return {};
    }
    const wil::unique_handle process{
        OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process_id)
    };
    wil::unique_handle token;
    wil::unique_handle primary;
    constexpr DWORD k_needed = TOKEN_QUERY | TOKEN_DUPLICATE | TOKEN_IMPERSONATE
                               | TOKEN_ASSIGN_PRIMARY | TOKEN_ADJUST_DEFAULT
                               | TOKEN_ADJUST_SESSIONID;
    if (!process || OpenProcessToken(process.get(), TOKEN_DUPLICATE, &token) == FALSE
        || DuplicateTokenEx(
               token.get(), k_needed, nullptr, SecurityImpersonation, TokenPrimary, &primary
           ) == FALSE) {
        return {};
    }
    return primary;
}

std::shared_ptr<void> act_as_shell_user() {
    const wil::unique_handle token = shell_user_token();
    if (!token || ImpersonateLoggedOnUser(token.get()) == FALSE) {
        return nullptr;
    }
    // Only its release matters; the pointer it holds is never used.
    static char acting = 0;
    return {&acting, [](char*) { RevertToSelf(); }};
}

} // namespace viewport::host::drop

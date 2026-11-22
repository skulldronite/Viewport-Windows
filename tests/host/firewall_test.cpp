#include "host/broker/firewall.hpp"

#include <windows.h>

#include <combaseapi.h>

#include <wil/resource.h>

#include <gtest/gtest.h>

#include <array>
#include <filesystem>

namespace viewport::host {
namespace {

[[nodiscard]] bool process_is_elevated() {
    wil::unique_handle token;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, token.put()) == FALSE) {
        return false;
    }
    TOKEN_ELEVATION elevation{};
    DWORD size = 0;
    return GetTokenInformation(token.get(), TokenElevation, &elevation, sizeof(elevation), &size)
               != FALSE
           && elevation.TokenIsElevated != 0;
}

[[nodiscard]] std::filesystem::path this_executable() {
    std::array<wchar_t, MAX_PATH> buffer{};
    const DWORD length =
        GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    return std::filesystem::path{std::wstring_view{buffer.data(), length}};
}

// Adding rules needs administrator rights; the unit tests deliberately run unelevated and never
// modify the firewall. The elevated path is verified manually on the host.
TEST(FirewallTest, AddingWithoutAdministratorRightsFailsCleanly) {
    if (process_is_elevated()) {
        GTEST_SKIP() << "running elevated: skipping so the test never changes the firewall";
    }
    const auto com = wil::CoInitializeEx_failfast(COINIT_APARTMENTTHREADED);
    const auto rule = FirewallRule::add(this_executable(), 45710);
    ASSERT_FALSE(rule.has_value());
    EXPECT_EQ(rule.error().kind(), ErrorKind::HResult);
    EXPECT_EQ(rule.error().native_code(), E_ACCESSDENIED) << rule.error().describe();
}

} // namespace
} // namespace viewport::host

#include "host/ipc/identity.hpp"

#include <windows.h>

#include <bcrypt.h>
#include <sddl.h>

#include <wil/resource.h>
#include <wil/token_helpers.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "common/error.hpp"

namespace viewport::host::ipc {

Result<std::wstring> random_hex(std::size_t bytes) {
    std::array<unsigned char, 32> buffer{};
    if (bytes == 0 || bytes > buffer.size()) {
        return make_unexpected(ErrorKind::InvalidArgument, "unusable random name length");
    }
    const std::span<unsigned char> random = std::span{buffer}.first(bytes);
    if (!BCRYPT_SUCCESS(BCryptGenRandom(
            nullptr,
            random.data(),
            static_cast<ULONG>(random.size()),
            BCRYPT_USE_SYSTEM_PREFERRED_RNG
        ))) {
        return make_unexpected(ErrorKind::Internal, "the system gave no random numbers");
    }
    std::wstring text;
    for (const unsigned char value : random) {
        text += std::format(L"{:02x}", value);
    }
    return text;
}

Result<std::wstring> current_user_sid() {
    wil::unique_tokeninfo_ptr<TOKEN_USER> user;
    if (const HRESULT result = wil::get_token_information_nothrow(user); FAILED(result)) {
        return std::unexpected{hresult_error("reading this user's SID", result)};
    }
    wil::unique_hlocal_string sid;
    if (ConvertSidToStringSidW(user->User.Sid, &sid) == FALSE) {
        return std::unexpected{last_win32_error("ConvertSidToStringSid")};
    }
    return std::wstring{sid.get()};
}

std::optional<DWORD> parse_process_id(std::wstring_view text) {
    constexpr std::uint64_t k_base = 10;
    std::uint64_t value = 0;
    for (const wchar_t digit : text) {
        if (digit < L'0' || digit > L'9') {
            return std::nullopt;
        }
        value = (value * k_base) + static_cast<std::uint64_t>(digit - L'0');
        if (value > std::numeric_limits<DWORD>::max()) {
            return std::nullopt;
        }
    }
    if (value == 0) {
        return std::nullopt;
    }
    return static_cast<DWORD>(value);
}

} // namespace viewport::host::ipc

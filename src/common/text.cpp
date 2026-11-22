#include "common/text.hpp"

#include <windows.h>

#include <cstddef>
#include <limits>
#include <string>
#include <string_view>
#include <utility>

#include "common/error.hpp"

namespace viewport {

namespace {

constexpr auto k_max_convertible = static_cast<std::size_t>(std::numeric_limits<int>::max());

// Errors are built directly (not via win32_error) because win32_error formats its message with
// to_utf8; going through it here could recurse if conversion itself keeps failing.
[[nodiscard]] Error conversion_error(std::string message) {
    return Error{ErrorKind::Win32, std::move(message), GetLastError()};
}

} // namespace

Result<std::string> to_utf8(std::wstring_view text) {
    if (text.empty()) {
        return std::string{};
    }
    if (text.size() > k_max_convertible) {
        return make_unexpected(ErrorKind::InvalidArgument, "text is too long to convert to UTF-8");
    }

    const int length = static_cast<int>(text.size());
    const int required =
        WideCharToMultiByte(CP_UTF8, 0, text.data(), length, nullptr, 0, nullptr, nullptr);
    if (required <= 0) {
        return std::unexpected{conversion_error("WideCharToMultiByte (size query) failed")};
    }

    std::string result(static_cast<std::size_t>(required), '\0');
    const int written = WideCharToMultiByte(
        CP_UTF8, 0, text.data(), length, result.data(), required, nullptr, nullptr
    );
    if (written != required) {
        return std::unexpected{conversion_error("WideCharToMultiByte failed")};
    }
    return result;
}

Result<std::wstring> to_wide(std::string_view text) {
    if (text.empty()) {
        return std::wstring{};
    }
    if (text.size() > k_max_convertible) {
        return make_unexpected(ErrorKind::InvalidArgument, "text is too long to convert to UTF-16");
    }

    const int length = static_cast<int>(text.size());
    const int required =
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), length, nullptr, 0);
    if (required <= 0) {
        if (GetLastError() == ERROR_NO_UNICODE_TRANSLATION) {
            return make_unexpected(ErrorKind::InvalidArgument, "text is not valid UTF-8");
        }
        return std::unexpected{conversion_error("MultiByteToWideChar (size query) failed")};
    }

    std::wstring result(static_cast<std::size_t>(required), L'\0');
    const int written = MultiByteToWideChar(
        CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), length, result.data(), required
    );
    if (written != required) {
        return std::unexpected{conversion_error("MultiByteToWideChar failed")};
    }
    return result;
}

} // namespace viewport

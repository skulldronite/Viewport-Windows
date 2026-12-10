#include "common/error.hpp"

#include <windows.h>

#include <array>
#include <cstdint>
#include <format>
#include <string>
#include <string_view>
#include <utility>

#include "common/text.hpp"

namespace viewport {

namespace {

constexpr std::string_view k_unknown_error = "Unknown error";

[[nodiscard]] constexpr bool is_trailing_noise(wchar_t character) noexcept {
    return character == L'\r' || character == L'\n' || character == L' ' || character == L'.';
}

} // namespace

Error::Error(ErrorKind kind, std::string message, std::int64_t native_code)
    : m_kind{kind}, m_native_code{native_code}, m_message{std::move(message)} {}

std::string Error::describe() const {
    switch (m_kind) {
        case ErrorKind::Win32:
            return std::format("{} (Win32 error {})", m_message, m_native_code);
        case ErrorKind::HResult:
            return std::format(
                "{} (HRESULT 0x{:08X})", m_message, static_cast<std::uint32_t>(m_native_code)
            );
        default:
            break;
    }
    if (m_native_code != 0) {
        return std::format("{} (code {})", m_message, m_native_code);
    }
    return m_message;
}

std::unexpected<Error> make_unexpected(ErrorKind kind, std::string message) {
    return std::unexpected<Error>{std::in_place, kind, std::move(message)};
}

Error win32_error(std::string_view context, std::uint32_t code) {
    return Error{
        ErrorKind::Win32, std::format("{} failed: {}", context, system_message(code)), code
    };
}

Error last_win32_error(std::string_view context) {
    return win32_error(context, GetLastError());
}

Error hresult_error(std::string_view context, std::int32_t result) {
    const auto code = static_cast<std::uint32_t>(result);
    return Error{
        ErrorKind::HResult, std::format("{} failed: {}", context, system_message(code)), result
    };
}

std::string system_message(std::uint32_t code) {
    constexpr DWORD k_flags = FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS;
    std::array<wchar_t, 512> buffer{};
    const DWORD length = FormatMessageW(
        k_flags, nullptr, code, 0, buffer.data(), static_cast<DWORD>(buffer.size()), nullptr
    );
    if (length == 0) {
        return std::string{k_unknown_error};
    }

    std::wstring_view text{buffer.data(), length};
    while (!text.empty() && is_trailing_noise(text.back())) {
        text.remove_suffix(1);
    }
    return to_utf8(text).value_or(std::string{k_unknown_error});
}

std::string_view to_string(ErrorKind kind) noexcept {
    switch (kind) {
        case ErrorKind::Internal:
            return "internal error";
        case ErrorKind::InvalidArgument:
            return "invalid argument";
        case ErrorKind::Win32:
            return "Win32 error";
        case ErrorKind::HResult:
            return "HRESULT error";
        case ErrorKind::Protocol:
            return "protocol error";
        case ErrorKind::Authentication:
            return "authentication failed";
        case ErrorKind::Unsupported:
            return "unsupported";
        case ErrorKind::Timeout:
            return "timed out";
        case ErrorKind::Closed:
            return "connection closed";
        case ErrorKind::Refused:
            return "refused";
    }
    return "unknown error kind";
}

} // namespace viewport

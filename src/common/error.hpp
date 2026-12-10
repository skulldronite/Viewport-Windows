// Error type used across Viewport.
//
// Expected failures (network, OS calls, malformed peer data) are returned as values through
// Result<T> / Status rather than thrown, so every call site shows where a failure is handled.

#pragma once

#include <cstdint>
#include <expected>
#include <string>
#include <string_view>

namespace viewport {

/// Broad category of a failure, so callers can react without parsing messages.
enum class ErrorKind : std::uint8_t {
    Internal,        ///< A broken invariant inside Viewport.
    InvalidArgument, ///< The caller passed something unusable.
    Win32,           ///< A Win32 API failed; native_code() holds the GetLastError() value.
    HResult,         ///< A COM/DirectX API failed; native_code() holds the HRESULT.
    Protocol,        ///< The peer sent malformed or out-of-range data.
    Authentication,  ///< Wrong PIN or a failed integrity check.
    Unsupported,     ///< The hardware or OS lacks a required capability.
    Timeout,         ///< An operation did not complete in time.
    Closed,          ///< The connection was closed by either side.
    Refused,         ///< The peer refused for good; asking again cannot help.
};

/// A failure: its kind, a human-readable message and the native OS code (if any).
class Error {
public:
    Error(ErrorKind kind, std::string message, std::int64_t native_code = 0);

    [[nodiscard]] ErrorKind kind() const noexcept { return m_kind; }
    [[nodiscard]] std::int64_t native_code() const noexcept { return m_native_code; }
    [[nodiscard]] const std::string& message() const noexcept { return m_message; }

    /// Message plus the native code in its conventional notation, for logs and dialogs.
    [[nodiscard]] std::string describe() const;

private:
    ErrorKind m_kind;
    std::int64_t m_native_code;
    std::string m_message;
};

template <typename T>
using Result = std::expected<T, Error>;

/// Result of an operation that produces no value.
using Status = std::expected<void, Error>;

/// Convenience for `return make_unexpected(ErrorKind::Protocol, "...");`.
[[nodiscard]] std::unexpected<Error> make_unexpected(ErrorKind kind, std::string message);

/// "<context> failed: <system message>" for a Win32 error code.
[[nodiscard]] Error win32_error(std::string_view context, std::uint32_t code);

/// win32_error() with the calling thread's GetLastError(). Call immediately after the failure.
[[nodiscard]] Error last_win32_error(std::string_view context);

/// "<context> failed: <system message>" for an HRESULT.
[[nodiscard]] Error hresult_error(std::string_view context, std::int32_t result);

/// The system's description of a Win32 error or HRESULT, in UTF-8, without trailing punctuation.
[[nodiscard]] std::string system_message(std::uint32_t code);

[[nodiscard]] std::string_view to_string(ErrorKind kind) noexcept;

} // namespace viewport

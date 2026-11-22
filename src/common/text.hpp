// UTF-8 <-> UTF-16 conversion.
//
// Viewport keeps text as UTF-8 (std::string) internally and on the wire, and converts to UTF-16
// (std::wstring) only at Win32 API boundaries.

#pragma once

#include <string>
#include <string_view>

#include "common/error.hpp"

namespace viewport {

/// Converts UTF-16 to UTF-8. Unpaired surrogates (which Win32 strings may contain) are replaced
/// with U+FFFD rather than rejected. Fails only for inputs too large for the Win32 converter.
[[nodiscard]] Result<std::string> to_utf8(std::wstring_view text);

/// Converts UTF-8 to UTF-16. Invalid UTF-8 is rejected with ErrorKind::InvalidArgument, because
/// this is used on data received from the network.
[[nodiscard]] Result<std::wstring> to_wide(std::string_view text);

} // namespace viewport

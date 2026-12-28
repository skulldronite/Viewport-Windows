// The third-party license texts built into the executable (THIRD-PARTY-LICENSES.txt, which is
// also copied beside it).

#pragma once

#include <string>
#include <string_view>

namespace viewport::about {

/// The id of the text among the executable's resources (see licenses.rc.in).
inline constexpr int k_licenses_resource = 101;

/// `text` with every line ending as the carriage return and line feed an edit box needs.
[[nodiscard]] std::string with_windows_line_endings(std::string_view text);

/// The built-in text, ready for an edit box; empty if the executable has none.
[[nodiscard]] std::string license_text();

} // namespace viewport::about

#include "about/license_text.hpp"

#include <windows.h>

#include <string>
#include <string_view>

namespace viewport::about {

std::string with_windows_line_endings(std::string_view text) {
    std::string result;
    result.reserve(text.size());
    for (const char character : text) {
        if (character == '\r') {
            continue;
        }
        if (character == '\n') {
            result += '\r';
        }
        result += character;
    }
    return result;
}

std::string license_text() {
    auto* const module = GetModuleHandleW(nullptr);
    // MAKEINTRESOURCEW is how a numbered resource is named.
    auto* const found =
        FindResourceW(module, MAKEINTRESOURCEW(k_licenses_resource), MAKEINTRESOURCEW(10));
    if (found == nullptr) {
        return {};
    }
    auto* const loaded = LoadResource(module, found);
    const auto* bytes = static_cast<const char*>(LockResource(loaded));
    if (bytes == nullptr) {
        return {};
    }
    return with_windows_line_endings({bytes, SizeofResource(module, found)});
}

} // namespace viewport::about

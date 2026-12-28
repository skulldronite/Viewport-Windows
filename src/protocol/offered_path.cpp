#include "protocol/offered_path.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <string>
#include <string_view>

#include "common/text.hpp"

namespace viewport::protocol {

namespace {

[[nodiscard]] wchar_t upper(wchar_t letter) noexcept {
    return letter >= L'a' && letter <= L'z' ? static_cast<wchar_t>(letter - L'a' + L'A') : letter;
}

/// Whether Windows would open a device instead of a file for this name, extension or not.
[[nodiscard]] bool is_device_name(std::wstring_view part) {
    std::wstring_view base = part.substr(0, part.find(L'.'));
    while (!base.empty() && base.back() == L' ') {
        base.remove_suffix(1);
    }
    std::wstring name{base};
    std::ranges::transform(name, name.begin(), upper);
    constexpr std::array k_devices{L"CON", L"PRN", L"AUX", L"NUL", L"CONIN$", L"CONOUT$"};
    if (std::ranges::any_of(k_devices, [&name](const wchar_t* device) { return name == device; })) {
        return true;
    }
    // COM0..COM9 and LPT0..LPT9, the digit also as a superscript one, two or three.
    constexpr std::wstring_view k_digits = L"0123456789\u00B9\u00B2\u00B3";
    return name.size() == 4 && (name.starts_with(L"COM") || name.starts_with(L"LPT"))
           && k_digits.contains(name.back());
}

[[nodiscard]] bool is_safe_part(std::wstring_view part) {
    constexpr std::wstring_view k_forbidden = L"<>:\"/|?*";
    constexpr wchar_t k_first_printable = L' ';
    if (part.empty() || part.back() == L'.' || part.back() == L' ') {
        return false; // this also refuses "." and ".."
    }
    const bool plain = std::ranges::all_of(part, [k_forbidden](wchar_t character) {
        return character >= k_first_printable && !k_forbidden.contains(character);
    });
    return plain && !is_device_name(part);
}

} // namespace

bool is_safe_offered_path(std::string_view path) {
    const auto wide = to_wide(path);
    if (!wide || wide->empty() || wide->size() > k_max_offered_path_units) {
        return false;
    }
    std::wstring_view rest{*wide};
    while (true) {
        const auto slash = rest.find(L'\\');
        if (!is_safe_part(rest.substr(0, slash))) {
            return false;
        }
        if (slash == std::wstring_view::npos) {
            return true;
        }
        rest.remove_prefix(slash + 1);
    }
}

} // namespace viewport::protocol

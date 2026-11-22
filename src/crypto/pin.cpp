#include "crypto/pin.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <ranges>
#include <span>
#include <string_view>
#include <utility>

#include "common/error.hpp"
#include "crypto/secret.hpp"
#include "crypto/sodium.hpp"

namespace viewport::crypto {

namespace {

constexpr std::uint32_t k_radix = 10;

/// 10^k_pin_digits: the number of distinct PINs.
[[nodiscard]] constexpr std::uint32_t pin_space() noexcept {
    std::uint32_t space = 1;
    for (std::size_t digit = 0; digit < k_pin_digits; ++digit) {
        space *= k_radix;
    }
    return space;
}

[[nodiscard]] constexpr bool is_ascii_digit(char character) noexcept {
    return character >= '0' && character <= '9';
}

} // namespace

Result<Pin> Pin::generate() {
    if (auto status = initialise(); !status) {
        return std::unexpected{std::move(status.error())};
    }

    // Digits are produced arithmetically (no string formatting), so no stray copies remain.
    std::uint32_t value = random_below(pin_space());
    Digits digits{};
    for (char& digit : std::views::reverse(digits)) {
        digit = static_cast<char>('0' + (value % k_radix));
        value /= k_radix;
    }
    Pin pin{digits};
    secure_zero(std::as_writable_bytes(std::span{digits}));
    return pin;
}

std::optional<Pin> Pin::parse(std::string_view text) {
    Digits digits{};
    std::size_t count = 0;
    std::optional<Pin> result;
    bool valid = true;
    for (const char character : text) {
        if (character == ' ') {
            continue;
        }
        if (!is_ascii_digit(character) || count == k_pin_digits) {
            valid = false;
            break;
        }
        digits.at(count) = character;
        ++count;
    }
    if (valid && count == k_pin_digits) {
        result = Pin{digits};
    }
    secure_zero(std::as_writable_bytes(std::span{digits}));
    return result;
}

Pin::~Pin() {
    secure_zero(std::as_writable_bytes(std::span{m_digits}));
}

std::string_view Pin::digits() const noexcept {
    return {m_digits.data(), m_digits.size()};
}

std::span<const std::byte> Pin::bytes() const noexcept {
    return std::as_bytes(std::span{m_digits});
}

} // namespace viewport::crypto

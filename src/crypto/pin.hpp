// The six-digit PIN the host shows and the user types on the client.
//
// A fresh PIN is generated for every session. It is the password input to the CPace handshake,
// so it never travels over the network; only an online guess per connection attempt is possible.

#pragma once

#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <string_view>

#include "common/error.hpp"

namespace viewport::crypto {

inline constexpr std::size_t k_pin_digits = 6;

class Pin {
public:
    /// A uniformly random PIN from the operating system's CSPRNG.
    [[nodiscard]] static Result<Pin> generate();

    /// Accepts exactly six ASCII digits; spaces anywhere are ignored ("123 456").
    [[nodiscard]] static std::optional<Pin> parse(std::string_view text);

    Pin(const Pin&) = default;
    Pin& operator=(const Pin&) = default;
    Pin(Pin&&) noexcept = default;
    Pin& operator=(Pin&&) noexcept = default;
    ~Pin();

    /// The six digits, e.g. "042917".
    [[nodiscard]] std::string_view digits() const noexcept;

    /// The digits as bytes, for use as the handshake password.
    [[nodiscard]] std::span<const std::byte> bytes() const noexcept;

private:
    using Digits = std::array<char, k_pin_digits>;

    explicit Pin(const Digits& digits) noexcept : m_digits{digits} {}

    Digits m_digits{};
};

} // namespace viewport::crypto

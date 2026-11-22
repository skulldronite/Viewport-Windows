// Thin, typed wrapper around the libsodium functions Viewport uses.
//
// libsodium takes `unsigned char*`; Viewport uses std::byte. The conversion lives here and
// nowhere else, so the rest of the crypto code stays free of casts.

#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

#include "common/error.hpp"

namespace viewport::crypto {

/// Initialises libsodium. Safe to call repeatedly and from several threads; every crypto entry
/// point calls it, so callers only need it to fail early (e.g. at program start).
[[nodiscard]] Status initialise();

/// Fills `bytes` from the operating system's CSPRNG.
void random_bytes(std::span<std::byte> bytes) noexcept;

/// Uniformly random value in [0, upper_bound), without modulo bias. upper_bound must be > 0.
[[nodiscard]] std::uint32_t random_below(std::uint32_t upper_bound) noexcept;

/// Compares two buffers in time independent of their contents. Different sizes are unequal.
[[nodiscard]] bool
constant_time_equal(std::span<const std::byte> left, std::span<const std::byte> right) noexcept;

namespace detail {

/// std::byte and unsigned char share size and alignment, and unsigned char may alias any object,
/// so these casts are well defined. Named like std::as_bytes / std::as_writable_bytes; separate
/// names avoid ambiguity, since a writable span converts to both span types.
[[nodiscard]] const unsigned char* as_uchar(std::span<const std::byte> bytes) noexcept;
[[nodiscard]] unsigned char* as_writable_uchar(std::span<std::byte> bytes) noexcept;

} // namespace detail

} // namespace viewport::crypto

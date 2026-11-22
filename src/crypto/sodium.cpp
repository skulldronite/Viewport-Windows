#include "crypto/sodium.hpp"

#include <sodium.h>

#include <cstddef>
#include <cstdint>
#include <span>

#include "common/error.hpp"
#include "crypto/secret.hpp"

namespace viewport::crypto {

namespace detail {

const unsigned char* as_uchar(std::span<const std::byte> bytes) noexcept {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): see header; byte <-> uchar.
    return reinterpret_cast<const unsigned char*>(bytes.data());
}

unsigned char* as_writable_uchar(std::span<std::byte> bytes) noexcept {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): see header; byte <-> uchar.
    return reinterpret_cast<unsigned char*>(bytes.data());
}

} // namespace detail

Status initialise() {
    // 0: initialised now, 1: already initialised, -1: failure.
    if (sodium_init() < 0) {
        return make_unexpected(ErrorKind::Unsupported, "libsodium could not be initialised");
    }
    return {};
}

void secure_zero(std::span<std::byte> bytes) noexcept {
    sodium_memzero(bytes.data(), bytes.size());
}

void random_bytes(std::span<std::byte> bytes) noexcept {
    randombytes_buf(bytes.data(), bytes.size());
}

std::uint32_t random_below(std::uint32_t upper_bound) noexcept {
    return randombytes_uniform(upper_bound);
}

bool constant_time_equal(
    std::span<const std::byte> left, std::span<const std::byte> right
) noexcept {
    if (left.size() != right.size()) {
        return false;
    }
    return sodium_memcmp(left.data(), right.data(), left.size()) == 0;
}

} // namespace viewport::crypto

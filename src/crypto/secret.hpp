// Containers for secret bytes (keys, PIN-derived values, shared secrets).
//
// Their memory is wiped with a write the compiler cannot optimise away when they are destroyed
// or moved from. They cannot be copied, so a secret exists in as few places as possible.

#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <span>
#include <utility>
#include <vector>

namespace viewport::crypto {

/// Overwrites memory with zeros in a way that is never elided.
void secure_zero(std::span<std::byte> bytes) noexcept;

/// A fixed-size secret.
template <std::size_t N>
class Secret {
public:
    Secret() noexcept = default;

    /// Copies `bytes` into a new secret.
    explicit Secret(std::span<const std::byte, N> bytes) noexcept {
        std::ranges::copy(bytes, m_bytes.begin());
    }

    ~Secret() { secure_zero(m_bytes); }

    Secret(const Secret&) = delete;
    Secret& operator=(const Secret&) = delete;

    Secret(Secret&& other) noexcept : m_bytes{other.m_bytes} { secure_zero(other.m_bytes); }

    Secret& operator=(Secret&& other) noexcept {
        if (this != &other) {
            m_bytes = other.m_bytes;
            secure_zero(other.m_bytes);
        }
        return *this;
    }

    [[nodiscard]] std::span<std::byte, N> bytes() noexcept { return m_bytes; }
    [[nodiscard]] std::span<const std::byte, N> bytes() const noexcept { return m_bytes; }
    [[nodiscard]] static constexpr std::size_t size() noexcept { return N; }

private:
    std::array<std::byte, N> m_bytes{};
};

/// A variable-size secret buffer that only grows by appending.
class SecretBuffer {
public:
    SecretBuffer() = default;
    explicit SecretBuffer(std::size_t capacity) { m_bytes.reserve(capacity); }

    ~SecretBuffer() { secure_zero(m_bytes); }

    SecretBuffer(const SecretBuffer&) = delete;
    SecretBuffer& operator=(const SecretBuffer&) = delete;

    SecretBuffer(SecretBuffer&& other) noexcept : m_bytes{std::exchange(other.m_bytes, {})} {}

    SecretBuffer& operator=(SecretBuffer&& other) noexcept {
        if (this != &other) {
            secure_zero(m_bytes);
            m_bytes = std::exchange(other.m_bytes, {});
        }
        return *this;
    }

    void append(std::span<const std::byte> chunk) {
        reserve_for(chunk.size());
        m_bytes.insert(m_bytes.end(), chunk.begin(), chunk.end());
    }

    void append(std::byte value) {
        reserve_for(1);
        m_bytes.push_back(value);
    }

    [[nodiscard]] std::span<const std::byte> bytes() const noexcept { return m_bytes; }
    [[nodiscard]] std::size_t size() const noexcept { return m_bytes.size(); }

private:
    /// Grows manually so the old allocation is wiped before it is freed (std::vector would
    /// otherwise release it with the secret still inside).
    void reserve_for(std::size_t additional) {
        const std::size_t required = m_bytes.size() + additional;
        if (required <= m_bytes.capacity()) {
            return;
        }
        std::vector<std::byte> larger;
        larger.reserve(std::max(required, m_bytes.capacity() * 2));
        larger.assign(m_bytes.begin(), m_bytes.end());
        secure_zero(m_bytes);
        m_bytes = std::move(larger);
    }

    std::vector<std::byte> m_bytes;
};

} // namespace viewport::crypto

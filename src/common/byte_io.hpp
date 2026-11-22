// Bounds-checked binary serialisation.
//
// All multi-byte integers on the wire are little-endian. ByteReader never reads past the end of
// its input: every read returns std::nullopt instead, and a failed read consumes nothing. This is
// the only way Viewport parses bytes received from the network.

#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace viewport {

/// Integer types that may appear on the wire (bool is encoded separately).
template <typename T>
concept WireInteger =
    std::integral<T> && !std::same_as<T, bool> && sizeof(T) <= sizeof(std::uint64_t);

namespace detail {

/// Converts between native and little-endian order (the operation is its own inverse).
template <WireInteger T>
[[nodiscard]] constexpr T little_endian(T value) noexcept {
    if constexpr (std::endian::native == std::endian::big) {
        return std::byteswap(value);
    } else {
        return value;
    }
}

} // namespace detail

/// Sequential reader over a borrowed byte span. The span must outlive the reader.
class ByteReader {
public:
    constexpr explicit ByteReader(std::span<const std::byte> data) noexcept : m_data{data} {}

    template <WireInteger T>
    [[nodiscard]] constexpr std::optional<T> read() noexcept {
        const auto bytes = read_bytes(sizeof(T));
        if (!bytes) {
            return std::nullopt;
        }
        std::array<std::byte, sizeof(T)> raw{};
        std::ranges::copy(*bytes, raw.begin());
        return detail::little_endian(std::bit_cast<T>(raw));
    }

    /// Reads one byte that must be exactly 0 or 1.
    [[nodiscard]] constexpr std::optional<bool> read_bool() noexcept {
        const std::size_t start = m_offset;
        const auto value = read<std::uint8_t>();
        if (!value || *value > 1) {
            m_offset = start;
            return std::nullopt;
        }
        return *value == 1;
    }

    /// Returns a view of the next `count` bytes (borrowed from the input).
    [[nodiscard]] constexpr std::optional<std::span<const std::byte>>
    read_bytes(std::size_t count) noexcept {
        if (count > remaining()) {
            return std::nullopt;
        }
        const auto bytes = m_data.subspan(m_offset, count);
        m_offset += count;
        return bytes;
    }

    /// Returns everything not yet read and moves to the end.
    [[nodiscard]] constexpr std::span<const std::byte> read_remaining() noexcept {
        const auto bytes = m_data.subspan(m_offset);
        m_offset = m_data.size();
        return bytes;
    }

    [[nodiscard]] constexpr std::size_t remaining() const noexcept {
        return m_data.size() - m_offset;
    }
    [[nodiscard]] constexpr bool empty() const noexcept { return remaining() == 0; }
    [[nodiscard]] constexpr std::size_t position() const noexcept { return m_offset; }

private:
    std::span<const std::byte> m_data;
    std::size_t m_offset = 0;
};

/// Appends little-endian values to an owned, growing buffer.
class ByteWriter {
public:
    ByteWriter() = default;
    explicit ByteWriter(std::size_t capacity) { m_buffer.reserve(capacity); }

    template <WireInteger T>
    void write(T value) {
        const auto raw =
            std::bit_cast<std::array<std::byte, sizeof(T)>>(detail::little_endian(value));
        m_buffer.insert(m_buffer.end(), raw.begin(), raw.end());
    }

    void write_bool(bool value) { write<std::uint8_t>(value ? 1U : 0U); }

    void write_bytes(std::span<const std::byte> bytes) {
        m_buffer.insert(m_buffer.end(), bytes.begin(), bytes.end());
    }

    [[nodiscard]] std::span<const std::byte> view() const noexcept { return m_buffer; }
    [[nodiscard]] std::size_t size() const noexcept { return m_buffer.size(); }
    void clear() noexcept { m_buffer.clear(); }

    /// Moves the bytes out; the writer is empty afterwards.
    [[nodiscard]] std::vector<std::byte> take() && noexcept { return std::exchange(m_buffer, {}); }

private:
    std::vector<std::byte> m_buffer;
};

} // namespace viewport

// Authenticated encryption for an established session (ChaCha20-Poly1305, IETF variant).
//
// Every direction of every channel has its own key, so a (key, nonce) pair is never reused:
// nonces are 4 zero bytes followed by a little-endian 64-bit message counter.
//
// - Stream*: the ordered, reliable TCP control channel. The counter is implicit, so a dropped,
//   replayed or reordered message fails authentication. After any failure the opener refuses
//   everything, because the stream can no longer be trusted.
// - Datagram*: UDP video and input. Each datagram carries its counter in an authenticated header
//   and passes through a replay window; bad datagrams are dropped individually.

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "common/error.hpp"
#include "crypto/replay_window.hpp"
#include "crypto/secret.hpp"

namespace viewport::crypto {

inline constexpr std::size_t k_key_size = 32;
inline constexpr std::size_t k_tag_size = 16;
/// Datagram header: u8 type + u64 counter (little-endian), authenticated but not encrypted.
inline constexpr std::size_t k_datagram_header_size = 1 + sizeof(std::uint64_t);
/// Bytes a sealed datagram adds to its payload.
inline constexpr std::size_t k_datagram_overhead = k_datagram_header_size + k_tag_size;

using Key = Secret<k_key_size>;

class StreamSealer {
public:
    explicit StreamSealer(Key key) noexcept : m_key{std::move(key)} {}

    /// Encrypts the next message of the stream.
    [[nodiscard]] Result<std::vector<std::byte>> seal(std::span<const std::byte> plaintext);

private:
    Key m_key;
    std::uint64_t m_counter = 0;
};

class StreamOpener {
public:
    explicit StreamOpener(Key key) noexcept : m_key{std::move(key)} {}

    /// Decrypts the next message; ErrorKind::Authentication if it was forged, altered, replayed
    /// or reordered. The opener then fails every later call too.
    [[nodiscard]] Result<std::vector<std::byte>> open(std::span<const std::byte> ciphertext);

private:
    Key m_key;
    std::uint64_t m_counter = 0;
    bool m_failed = false;
};

struct Datagram {
    std::uint8_t type = 0;
    std::vector<std::byte> payload;
};

class DatagramSealer {
public:
    explicit DatagramSealer(Key key) noexcept : m_key{std::move(key)} {}

    /// Produces [type][counter][ciphertext + tag]; the type travels in the clear but is
    /// authenticated, so receivers can route without decrypting and attackers cannot alter it.
    [[nodiscard]] Result<std::vector<std::byte>>
    seal(std::uint8_t type, std::span<const std::byte> payload);

private:
    Key m_key;
    std::uint64_t m_counter = 0;
};

class DatagramOpener {
public:
    explicit DatagramOpener(Key key) noexcept : m_key{std::move(key)} {}

    /// std::nullopt for anything malformed, forged or replayed; such datagrams are just dropped.
    [[nodiscard]] std::optional<Datagram> open(std::span<const std::byte> datagram);

private:
    Key m_key;
    ReplayWindow m_window;
};

} // namespace viewport::crypto

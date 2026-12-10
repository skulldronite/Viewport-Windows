// Messages of the unauthenticated handshake that runs before the encrypted session.
//
// They are the only bytes Viewport parses from a peer that has not proven knowledge of the PIN,
// so every message has a fixed size and is validated completely.
//
//   client -> host  ClientHello  [type][magic][version][credential kind][client nonce]
//   host -> client  HostHello    [type][magic][version][host nonce][Yb]   (or Reject)
//   client -> host  ClientProof  [type][Ya][client confirmation]
//   host -> client  HostProof    [type][host confirmation]                (or Reject)

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <variant>
#include <vector>

#include "common/error.hpp"
#include "crypto/cpace.hpp"
#include "crypto/credential.hpp"

namespace viewport::crypto {

inline constexpr std::size_t k_handshake_nonce_size = 16;
inline constexpr std::size_t k_confirmation_size = 32; ///< HMAC-SHA-512-256 tag.

using HandshakeNonce = std::array<std::byte, k_handshake_nonce_size>;
using Confirmation = std::array<std::byte, k_confirmation_size>;

enum class RejectReason : std::uint8_t {
    WrongPin = 1,
    VersionMismatch = 2,
    Busy = 3,      ///< Another client is connected.
    LockedOut = 4, ///< Too many wrong PINs; the host has generated a new one.
    ProtocolError = 5,
    ResumeUnavailable = 6, ///< The host is not waiting for this client to come back.
};

struct ClientHello {
    std::uint16_t version = 0;
    CredentialKind credential = CredentialKind::Pin;
    HandshakeNonce nonce{};

    bool operator==(const ClientHello&) const = default;
};

struct HostHello {
    std::uint16_t version = 0;
    HandshakeNonce nonce{};
    cpace::Element share{}; ///< Yb

    bool operator==(const HostHello&) const = default;
};

struct ClientProof {
    cpace::Element share{}; ///< Ya
    Confirmation confirmation{};

    bool operator==(const ClientProof&) const = default;
};

struct HostProof {
    Confirmation confirmation{};

    bool operator==(const HostProof&) const = default;
};

struct Reject {
    RejectReason reason = RejectReason::ProtocolError;

    bool operator==(const Reject&) const = default;
};

using HandshakeMessage = std::variant<ClientHello, HostHello, ClientProof, HostProof, Reject>;

/// Encoded size of a HostHello without its share: the part bound into the key as ADb.
inline constexpr std::size_t k_host_hello_header_size = 1 + 4 + 2 + k_handshake_nonce_size;

[[nodiscard]] std::vector<std::byte> encode_handshake_message(const HandshakeMessage& message);

/// Parses one complete message; ErrorKind::Protocol for anything malformed (including a wrong
/// magic number). The version is returned as sent; checking it is the handshake's job.
[[nodiscard]] Result<HandshakeMessage> decode_handshake_message(std::span<const std::byte> bytes);

} // namespace viewport::crypto

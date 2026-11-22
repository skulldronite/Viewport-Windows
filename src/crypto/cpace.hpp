// CPace password-authenticated key exchange, cipher suite CPACE-RISTR255-SHA512, as specified
// in draft-irtf-cfrg-cpace-21 (initiator-responder setting).
//
// Each function is one named step of the draft, so each can be checked against the draft's test
// vectors (Appendix B.3). Values derived from the password are held in wiping containers.

#pragma once

#include <array>
#include <cstddef>
#include <initializer_list>
#include <optional>
#include <span>
#include <vector>

#include "crypto/secret.hpp"

namespace viewport::crypto::cpace {

inline constexpr std::size_t k_element_size = 32; ///< Encoded ristretto255 group element.
inline constexpr std::size_t k_scalar_size = 32;
inline constexpr std::size_t k_isk_size = 64; ///< SHA-512 output.

/// A public group element (the shares Ya and Yb that go over the wire).
using Element = std::array<std::byte, k_element_size>;
/// The password-derived generator g. Anyone holding it could test PINs offline.
using Generator = Secret<k_element_size>;
using Scalar = Secret<k_scalar_size>;
/// The Diffie-Hellman result K.
using SharedPoint = Secret<k_element_size>;
/// The intermediate session key.
using Isk = Secret<k_isk_size>;

/// lv_cat(...): every part prefixed with its length in LEB128. For public data only.
[[nodiscard]] std::vector<std::byte>
lv_cat(std::initializer_list<std::span<const std::byte>> parts);

/// generator_string(G.DSI, PRS, CI, sid, H.s_in_bytes). Contains the password.
[[nodiscard]] SecretBuffer generator_string(
    std::span<const std::byte> password,
    std::span<const std::byte> channel_identifier,
    std::span<const std::byte> session_id
);

/// calculate_generator: g = element_derivation(SHA-512(generator_string)).
[[nodiscard]] Generator calculate_generator(
    std::span<const std::byte> password,
    std::span<const std::byte> channel_identifier,
    std::span<const std::byte> session_id
);

/// sample_scalar: a uniformly random scalar in [1, group order).
[[nodiscard]] Scalar sample_scalar();

/// Y = y * g. std::nullopt only if the result is the neutral element (never for valid inputs).
[[nodiscard]] std::optional<Element> public_share(const Scalar& scalar, const Generator& generator);

/// scalar_mult_vfy(y, X): K = y * X. std::nullopt if X is not a valid encoding or K is the
/// neutral element; the protocol MUST then abort.
[[nodiscard]] std::optional<SharedPoint>
scalar_mult_vfy(const Scalar& scalar, std::span<const std::byte, k_element_size> peer_share);

/// ISK = SHA-512(lv_cat(G.DSI || "_ISK", sid, K) || lv_cat(Ya, ADa) || lv_cat(Yb, ADb)).
[[nodiscard]] Isk derive_isk(
    std::span<const std::byte> session_id,
    const SharedPoint& shared_point,
    std::span<const std::byte, k_element_size> initiator_share,
    std::span<const std::byte> initiator_data,
    std::span<const std::byte, k_element_size> responder_share,
    std::span<const std::byte> responder_data
);

} // namespace viewport::crypto::cpace

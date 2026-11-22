#include "crypto/cpace.hpp"

#include <sodium.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <initializer_list>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#include "crypto/secret.hpp"
#include "crypto/sodium.hpp"

namespace viewport::crypto::cpace {

namespace {

using detail::as_uchar;
using detail::as_writable_uchar;

static_assert(k_element_size == crypto_core_ristretto255_BYTES);
static_assert(k_scalar_size == crypto_core_ristretto255_SCALARBYTES);
static_assert(k_isk_size == crypto_hash_sha512_BYTES);

constexpr std::string_view k_dsi = "CPaceRistretto255";
constexpr std::string_view k_dsi_isk = "CPaceRistretto255_ISK";
/// SHA-512 input block size (H.s_in_bytes).
constexpr std::size_t k_hash_block_size = 128;
/// Upper bound on generator_string's size for the inputs Viewport uses (capacity hint only).
constexpr std::size_t k_typical_generator_string_size = 256;

[[nodiscard]] std::span<const std::byte> bytes_of(std::string_view text) noexcept {
    return std::as_bytes(std::span{text.data(), text.size()});
}

/// LEB128 encoding of a length: 7 bits per byte, least significant first.
class Leb128 {
public:
    explicit Leb128(std::size_t value) noexcept {
        constexpr unsigned k_payload_bits = 7;
        constexpr std::size_t k_payload_mask = (std::size_t{1} << k_payload_bits) - 1;
        constexpr std::byte k_continuation{0x80};
        bool more = true;
        while (more) {
            auto byte = static_cast<std::byte>(value & k_payload_mask);
            value >>= k_payload_bits;
            more = value != 0;
            if (more) {
                byte |= k_continuation;
            }
            m_bytes.at(m_size) = byte;
            ++m_size;
        }
    }

    [[nodiscard]] std::span<const std::byte> bytes() const noexcept {
        return std::span{m_bytes}.first(m_size);
    }

private:
    std::array<std::byte, 10> m_bytes{}; // ceil(64 / 7) bytes cover any std::size_t
    std::size_t m_size = 0;
};

/// len(prepend_len(data)).
[[nodiscard]] std::size_t prefixed_size(std::size_t data_size) noexcept {
    return Leb128{data_size}.bytes().size() + data_size;
}

void append_prefixed(SecretBuffer& out, std::span<const std::byte> data) {
    out.append(Leb128{data.size()}.bytes());
    out.append(data);
}

void sha512(std::span<std::byte, crypto_hash_sha512_BYTES> out, std::span<const std::byte> in) {
    crypto_hash_sha512(as_writable_uchar(out), as_uchar(in), in.size());
}

} // namespace

std::vector<std::byte> lv_cat(std::initializer_list<std::span<const std::byte>> parts) {
    std::vector<std::byte> out;
    for (const auto part : parts) {
        const Leb128 length{part.size()};
        out.insert(out.end(), length.bytes().begin(), length.bytes().end());
        out.insert(out.end(), part.begin(), part.end());
    }
    return out;
}

SecretBuffer generator_string(
    std::span<const std::byte> password,
    std::span<const std::byte> channel_identifier,
    std::span<const std::byte> session_id
) {
    // len_zpad = max(0, s_in_bytes - 1 - len(prepend_len(PRS)) - len(prepend_len(DSI)))
    const std::size_t used = 1 + prefixed_size(password.size()) + prefixed_size(k_dsi.size());
    const std::size_t padding = used < k_hash_block_size ? k_hash_block_size - used : 0;
    constexpr std::array<std::byte, k_hash_block_size> k_zeros{};

    SecretBuffer out{k_typical_generator_string_size};
    append_prefixed(out, bytes_of(k_dsi));
    append_prefixed(out, password);
    append_prefixed(out, std::span{k_zeros}.first(padding));
    append_prefixed(out, channel_identifier);
    append_prefixed(out, session_id);
    return out;
}

Generator calculate_generator(
    std::span<const std::byte> password,
    std::span<const std::byte> channel_identifier,
    std::span<const std::byte> session_id
) {
    const SecretBuffer input = generator_string(password, channel_identifier, session_id);
    Secret<crypto_hash_sha512_BYTES> hash;
    sha512(hash.bytes(), input.bytes());

    Generator generator;
    crypto_core_ristretto255_from_hash(
        as_writable_uchar(generator.bytes()), as_uchar(std::as_const(hash).bytes())
    );
    return generator;
}

Scalar sample_scalar() {
    Scalar scalar;
    crypto_core_ristretto255_scalar_random(as_writable_uchar(scalar.bytes()));
    return scalar;
}

std::optional<Element> public_share(const Scalar& scalar, const Generator& generator) {
    Element share{};
    const int result = crypto_scalarmult_ristretto255(
        as_writable_uchar(share), as_uchar(scalar.bytes()), as_uchar(generator.bytes())
    );
    if (result != 0) {
        return std::nullopt;
    }
    return share;
}

std::optional<SharedPoint>
scalar_mult_vfy(const Scalar& scalar, std::span<const std::byte, k_element_size> peer_share) {
    // libsodium rejects invalid encodings and returns -1 if the product is the neutral element.
    SharedPoint shared;
    const int result = crypto_scalarmult_ristretto255(
        as_writable_uchar(shared.bytes()), as_uchar(scalar.bytes()), as_uchar(peer_share)
    );
    if (result != 0) {
        return std::nullopt;
    }
    return shared;
}

Isk derive_isk(
    std::span<const std::byte> session_id,
    const SharedPoint& shared_point,
    std::span<const std::byte, k_element_size> initiator_share,
    std::span<const std::byte> initiator_data,
    std::span<const std::byte, k_element_size> responder_share,
    std::span<const std::byte> responder_data
) {
    SecretBuffer input{k_typical_generator_string_size};
    append_prefixed(input, bytes_of(k_dsi_isk));
    append_prefixed(input, session_id);
    append_prefixed(input, shared_point.bytes());
    // transcript_ir(Ya, ADa, Yb, ADb) = lv_cat(Ya, ADa) || lv_cat(Yb, ADb)
    append_prefixed(input, initiator_share);
    append_prefixed(input, initiator_data);
    append_prefixed(input, responder_share);
    append_prefixed(input, responder_data);

    Isk isk;
    sha512(isk.bytes(), input.bytes());
    return isk;
}

} // namespace viewport::crypto::cpace

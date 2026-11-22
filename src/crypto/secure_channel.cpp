#include "crypto/secure_channel.hpp"

#include <sodium.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "common/byte_io.hpp"
#include "common/error.hpp"
#include "crypto/sodium.hpp"
#include "protocol/constants.hpp"
#include "protocol/datagram.hpp"

namespace viewport::crypto {

// The protocol layer budgets datagram space with this figure; it must match reality.
static_assert(k_datagram_overhead == protocol::k_datagram_encryption_overhead);

namespace {

using detail::as_uchar;
using detail::as_writable_uchar;

static_assert(k_key_size == crypto_aead_chacha20poly1305_ietf_KEYBYTES);
static_assert(k_tag_size == crypto_aead_chacha20poly1305_ietf_ABYTES);

constexpr std::size_t k_nonce_size = crypto_aead_chacha20poly1305_ietf_NPUBBYTES;
constexpr std::size_t k_counter_offset = k_nonce_size - sizeof(std::uint64_t);
constexpr std::uint64_t k_last_counter = std::numeric_limits<std::uint64_t>::max();

using Nonce = std::array<std::byte, k_nonce_size>;

[[nodiscard]] Nonce make_nonce(std::uint64_t counter) noexcept {
    Nonce nonce{};
    for (std::size_t index = 0; index < sizeof(counter); ++index) {
        nonce.at(k_counter_offset + index) = static_cast<std::byte>(counter >> (8U * index));
    }
    return nonce;
}

[[nodiscard]] std::vector<std::byte> encrypt(
    const Key& key,
    std::uint64_t counter,
    std::span<const std::byte> header,
    std::span<const std::byte> plaintext
) {
    const Nonce nonce = make_nonce(counter);
    std::vector<std::byte> out(header.size() + plaintext.size() + k_tag_size);
    std::ranges::copy(header, out.begin());
    const auto body = std::span{out}.subspan(header.size());
    unsigned long long written = 0;
    crypto_aead_chacha20poly1305_ietf_encrypt(
        as_writable_uchar(body),
        &written,
        as_uchar(plaintext),
        plaintext.size(),
        as_uchar(header),
        header.size(),
        nullptr,
        as_uchar(nonce),
        as_uchar(key.bytes())
    );
    return out;
}

/// Decrypts and authenticates; std::nullopt on any failure.
[[nodiscard]] std::optional<std::vector<std::byte>> decrypt(
    const Key& key,
    std::uint64_t counter,
    std::span<const std::byte> header,
    std::span<const std::byte> ciphertext
) {
    if (ciphertext.size() < k_tag_size) {
        return std::nullopt;
    }
    const Nonce nonce = make_nonce(counter);
    std::vector<std::byte> plaintext(ciphertext.size() - k_tag_size);
    unsigned long long written = 0;
    const int result = crypto_aead_chacha20poly1305_ietf_decrypt(
        as_writable_uchar(plaintext),
        &written,
        nullptr,
        as_uchar(ciphertext),
        ciphertext.size(),
        as_uchar(header),
        header.size(),
        as_uchar(nonce),
        as_uchar(key.bytes())
    );
    if (result != 0) {
        return std::nullopt;
    }
    return plaintext;
}

} // namespace

Result<std::vector<std::byte>> StreamSealer::seal(std::span<const std::byte> plaintext) {
    if (plaintext.size() > protocol::k_max_control_message_size) {
        return make_unexpected(ErrorKind::InvalidArgument, "control message is too large");
    }
    if (m_counter == k_last_counter) {
        return make_unexpected(ErrorKind::Closed, "control channel message limit reached");
    }
    auto sealed = encrypt(m_key, m_counter, {}, plaintext);
    ++m_counter;
    return sealed;
}

Result<std::vector<std::byte>> StreamOpener::open(std::span<const std::byte> ciphertext) {
    const auto fail = [this] {
        m_failed = true;
        return make_unexpected(ErrorKind::Authentication, "control message failed authentication");
    };
    if (m_failed || m_counter == k_last_counter
        || ciphertext.size() > protocol::k_max_control_message_size + k_tag_size) {
        return fail();
    }
    auto plaintext = decrypt(m_key, m_counter, {}, ciphertext);
    if (!plaintext) {
        return fail();
    }
    ++m_counter;
    return std::move(*plaintext);
}

Result<std::vector<std::byte>>
DatagramSealer::seal(std::uint8_t type, std::span<const std::byte> payload) {
    if (payload.size() + k_datagram_overhead > protocol::k_max_datagram_size) {
        return make_unexpected(ErrorKind::InvalidArgument, "datagram payload is too large");
    }
    if (m_counter == k_last_counter) {
        return make_unexpected(ErrorKind::Closed, "datagram counter exhausted");
    }
    ByteWriter header{k_datagram_header_size};
    header.write(type);
    header.write(m_counter);
    auto sealed = encrypt(m_key, m_counter, header.view(), payload);
    ++m_counter;
    return sealed;
}

std::optional<Datagram> DatagramOpener::open(std::span<const std::byte> datagram) {
    if (datagram.size() < k_datagram_overhead || datagram.size() > protocol::k_max_datagram_size) {
        return std::nullopt;
    }
    ByteReader reader{datagram};
    const auto type = reader.read<std::uint8_t>();
    const auto counter = reader.read<std::uint64_t>();
    if (!type || !counter || !m_window.is_acceptable(*counter)) {
        return std::nullopt;
    }

    const auto header = datagram.first(k_datagram_header_size);
    auto payload = decrypt(m_key, *counter, header, reader.read_remaining());
    if (!payload || !m_window.accept(*counter)) {
        return std::nullopt;
    }
    return Datagram{.type = *type, .payload = std::move(*payload)};
}

} // namespace viewport::crypto

// What a handshake is keyed with: the PIN the host shows, or a resume key.
//
// A resume key comes out of every successful handshake (see handshake.hpp). Both sides keep it
// in memory only, so that a client whose connection dropped can return to the same host
// without anyone typing a new PIN. It is 32 random-looking bytes, so unlike a PIN it cannot be
// guessed even offline; each one is used at most once, because every handshake produces the
// next.

#pragma once

#include <cstdint>
#include <span>

#include "crypto/pin.hpp"
#include "crypto/secret.hpp"
#include "crypto/secure_channel.hpp"

namespace viewport::crypto {

/// Sent in ClientHello, so the host knows which secret to answer with.
enum class CredentialKind : std::uint8_t {
    Pin = 1,
    Resume = 2,
    Bulk = 3, ///< A further connection of a running session (the clipboard).
};

class Credential {
public:
    [[nodiscard]] static Credential from_pin(const Pin& pin);
    [[nodiscard]] static Credential from_resume_key(const Key& key);
    [[nodiscard]] static Credential from_bulk_key(const Key& key);

    [[nodiscard]] CredentialKind kind() const noexcept { return m_kind; }

    /// The CPace password.
    [[nodiscard]] std::span<const std::byte> bytes() const noexcept { return m_secret.bytes(); }

private:
    Credential(CredentialKind kind, std::span<const std::byte> secret);

    CredentialKind m_kind;
    SecretBuffer m_secret;
};

} // namespace viewport::crypto

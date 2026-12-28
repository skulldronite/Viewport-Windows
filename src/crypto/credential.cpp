#include "crypto/credential.hpp"

#include <span>

#include "crypto/pin.hpp"
#include "crypto/secret.hpp"
#include "crypto/secure_channel.hpp"

namespace viewport::crypto {

Credential::Credential(CredentialKind kind, std::span<const std::byte> secret)
    : m_kind{kind}, m_secret{secret.size()} {
    m_secret.append(secret);
}

Credential Credential::from_pin(const Pin& pin) {
    return Credential{CredentialKind::Pin, pin.bytes()};
}

Credential Credential::from_resume_key(const Key& key) {
    return Credential{CredentialKind::Resume, key.bytes()};
}

Credential Credential::from_bulk_key(const Key& key) {
    return Credential{CredentialKind::Bulk, key.bytes()};
}

} // namespace viewport::crypto

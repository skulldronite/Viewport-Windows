#include "crypto/handshake.hpp"

#include <sodium.h>

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "common/error.hpp"
#include "crypto/cpace.hpp"
#include "crypto/credential.hpp"
#include "crypto/handshake_messages.hpp"
#include "crypto/secret.hpp"
#include "crypto/secure_channel.hpp"
#include "crypto/sodium.hpp"
#include "protocol/constants.hpp"

namespace viewport::crypto {

namespace {

using detail::as_uchar;
using detail::as_writable_uchar;

static_assert(k_confirmation_size == crypto_auth_hmacsha512256_BYTES);
static_assert(k_key_size == crypto_auth_hmacsha512256_KEYBYTES);

constexpr std::string_view k_client_identity = "ViewportClient";
constexpr std::string_view k_host_identity = "ViewportHost";
constexpr std::string_view k_kdf_salt = "Viewport/1 session keys";
constexpr std::string_view k_label_c2h_control = "client-to-host control";
constexpr std::string_view k_label_h2c_control = "host-to-client control";
constexpr std::string_view k_label_c2h_datagram = "client-to-host datagram";
constexpr std::string_view k_label_h2c_datagram = "host-to-client datagram";
constexpr std::string_view k_label_client_confirmation = "client confirmation key";
constexpr std::string_view k_label_host_confirmation = "host confirmation key";
constexpr std::string_view k_label_resume = "resume key";
constexpr std::string_view k_label_bulk = "bulk connection key";
constexpr std::string_view k_client_confirmation_message = "Viewport client confirmation";
constexpr std::string_view k_host_confirmation_message = "Viewport host confirmation";

using Prk = Secret<crypto_kdf_hkdf_sha512_KEYBYTES>;

struct DerivedKeys {
    SessionKeys session;
    Key client_confirmation;
    Key host_confirmation;
};

[[nodiscard]] std::span<const std::byte> bytes_of(std::string_view text) noexcept {
    return std::as_bytes(std::span{text.data(), text.size()});
}

[[nodiscard]] std::vector<std::byte> channel_identifier() {
    return cpace::lv_cat({bytes_of(k_client_identity), bytes_of(k_host_identity)});
}

[[nodiscard]] std::vector<std::byte>
session_id(const HandshakeNonce& client_nonce, const HandshakeNonce& host_nonce) {
    std::vector<std::byte> id(client_nonce.begin(), client_nonce.end());
    id.insert(id.end(), host_nonce.begin(), host_nonce.end());
    return id;
}

[[nodiscard]] bool expand(Key& out, std::string_view label, const Prk& prk) {
    return crypto_kdf_hkdf_sha512_expand(
               as_writable_uchar(out.bytes()),
               out.bytes().size(),
               label.data(),
               label.size(),
               as_uchar(prk.bytes())
           )
           == 0;
}

[[nodiscard]] Result<DerivedKeys> derive_keys(const cpace::Isk& isk) {
    Prk prk;
    crypto_kdf_hkdf_sha512_extract(
        as_writable_uchar(prk.bytes()),
        as_uchar(bytes_of(k_kdf_salt)),
        k_kdf_salt.size(),
        as_uchar(isk.bytes()),
        isk.bytes().size()
    );
    DerivedKeys keys;
    const bool expanded = expand(keys.session.client_to_host_control, k_label_c2h_control, prk)
                          && expand(keys.session.host_to_client_control, k_label_h2c_control, prk)
                          && expand(keys.session.client_to_host_datagram, k_label_c2h_datagram, prk)
                          && expand(keys.session.host_to_client_datagram, k_label_h2c_datagram, prk)
                          && expand(keys.session.resume, k_label_resume, prk)
                          && expand(keys.session.bulk, k_label_bulk, prk)
                          && expand(keys.client_confirmation, k_label_client_confirmation, prk)
                          && expand(keys.host_confirmation, k_label_host_confirmation, prk);
    if (!expanded) {
        return make_unexpected(ErrorKind::Internal, "session key derivation failed");
    }
    return keys;
}

[[nodiscard]] Confirmation confirmation_tag(const Key& key, std::string_view message) {
    Confirmation tag{};
    crypto_auth_hmacsha512256(
        as_writable_uchar(tag), as_uchar(bytes_of(message)), message.size(), as_uchar(key.bytes())
    );
    return tag;
}

[[nodiscard]] bool verify_tag(const Key& key, std::string_view message, const Confirmation& tag) {
    return crypto_auth_hmacsha512256_verify(
               as_uchar(tag), as_uchar(bytes_of(message)), message.size(), as_uchar(key.bytes())
           )
           == 0;
}

/// Shared by both roles: CPace ISK, then the key schedule.
[[nodiscard]] Result<DerivedKeys> run_key_schedule(
    std::span<const std::byte> sid,
    const cpace::SharedPoint& shared_point,
    const cpace::Element& client_share,
    std::span<const std::byte> client_hello,
    const cpace::Element& host_share,
    std::span<const std::byte> host_hello
) {
    const auto host_data = host_hello.first(k_host_hello_header_size);
    const auto isk =
        cpace::derive_isk(sid, shared_point, client_share, client_hello, host_share, host_data);
    return derive_keys(isk);
}

[[nodiscard]] Error error_for_reject(RejectReason reason) {
    switch (reason) {
        case RejectReason::WrongPin:
            return Error{ErrorKind::Authentication, "The host did not accept the PIN."};
        case RejectReason::VersionMismatch:
            return Error{ErrorKind::Unsupported, "The host runs a different Viewport version."};
        case RejectReason::Busy:
            return Error{ErrorKind::Closed, "The host is already in use by another client."};
        case RejectReason::LockedOut:
            return Error{
                ErrorKind::Authentication, "Too many wrong PINs. The host is now showing a new PIN."
            };
        case RejectReason::ResumeUnavailable:
            return Error{ErrorKind::Refused, "The host is no longer waiting for this computer."};
        case RejectReason::ProtocolError:
            break;
    }
    return Error{ErrorKind::Protocol, "The host rejected the connection."};
}

[[nodiscard]] std::unexpected<Error> protocol_error(std::string message) {
    return make_unexpected(ErrorKind::Protocol, std::move(message));
}

[[nodiscard]] std::vector<std::byte>
encode_client_hello(CredentialKind credential, const HandshakeNonce& nonce) {
    return encode_handshake_message(
        ClientHello{
            .version = protocol::k_protocol_version,
            .credential = credential,
            .nonce = nonce,
        }
    );
}

} // namespace

// --- Client -----------------------------------------------------------------------------------

ClientHandshake::ClientHandshake(Credential credential, const HandshakeNonce& nonce)
    : m_credential{std::move(credential)},
      m_nonce{nonce},
      m_hello{encode_client_hello(m_credential.kind(), nonce)} {}

Result<ClientHandshake> ClientHandshake::start(Credential credential) {
    if (auto status = initialise(); !status) {
        return std::unexpected{std::move(status.error())};
    }
    HandshakeNonce nonce{};
    random_bytes(nonce);
    return ClientHandshake{std::move(credential), nonce};
}

Result<std::vector<std::byte>> ClientHandshake::on_host_hello(std::span<const std::byte> message) {
    if (m_stage != Stage::AwaitingHostHello) {
        return make_unexpected(ErrorKind::Internal, "unexpected HostHello");
    }
    m_stage = Stage::Finished; // until this step succeeds

    auto decoded = decode_handshake_message(message);
    if (!decoded) {
        return std::unexpected{std::move(decoded.error())};
    }
    if (const auto* reject = std::get_if<Reject>(&*decoded)) {
        return std::unexpected{error_for_reject(reject->reason)};
    }
    const auto* host = std::get_if<HostHello>(&*decoded);
    if (host == nullptr) {
        return protocol_error("expected HostHello");
    }
    if (host->version != protocol::k_protocol_version) {
        return make_unexpected(
            ErrorKind::Unsupported, "The host runs a different Viewport version."
        );
    }

    const auto sid = session_id(m_nonce, host->nonce);
    const auto generator =
        cpace::calculate_generator(m_credential.bytes(), channel_identifier(), sid);
    const auto scalar = cpace::sample_scalar();
    const auto share = cpace::public_share(scalar, generator);
    const auto shared_point = cpace::scalar_mult_vfy(scalar, host->share);
    if (!share || !shared_point) {
        return protocol_error("the host sent an invalid key share");
    }

    auto keys = run_key_schedule(sid, *shared_point, *share, m_hello, host->share, message);
    if (!keys) {
        return std::unexpected{std::move(keys.error())};
    }
    const ClientProof proof{
        .share = *share,
        .confirmation = confirmation_tag(keys->client_confirmation, k_client_confirmation_message),
    };
    m_session = std::move(keys->session);
    m_host_confirmation_key = std::move(keys->host_confirmation);
    m_stage = Stage::AwaitingHostProof;
    return encode_handshake_message(proof);
}

Result<SessionKeys> ClientHandshake::on_host_proof(std::span<const std::byte> message) {
    if (m_stage != Stage::AwaitingHostProof) {
        return make_unexpected(ErrorKind::Internal, "unexpected HostProof");
    }
    m_stage = Stage::Finished;

    auto decoded = decode_handshake_message(message);
    if (!decoded) {
        return std::unexpected{std::move(decoded.error())};
    }
    if (const auto* reject = std::get_if<Reject>(&*decoded)) {
        return std::unexpected{error_for_reject(reject->reason)};
    }
    const auto* proof = std::get_if<HostProof>(&*decoded);
    if (proof == nullptr) {
        return protocol_error("expected HostProof");
    }
    if (!verify_tag(m_host_confirmation_key, k_host_confirmation_message, proof->confirmation)) {
        return make_unexpected(
            ErrorKind::Authentication, "The host could not prove it knows the PIN."
        );
    }
    return std::move(m_session);
}

// --- Host -------------------------------------------------------------------------------------

Result<ClientHello> read_client_hello(std::span<const std::byte> message) {
    auto decoded = decode_handshake_message(message);
    if (!decoded) {
        return std::unexpected{std::move(decoded.error())};
    }
    const auto* client = std::get_if<ClientHello>(&*decoded);
    if (client == nullptr) {
        return protocol_error("expected ClientHello");
    }
    return *client;
}

Result<HostHandshake>
HostHandshake::accept(const Credential& credential, std::span<const std::byte> client_hello) {
    if (auto status = initialise(); !status) {
        return std::unexpected{std::move(status.error())};
    }
    const auto client = read_client_hello(client_hello);
    if (!client) {
        return std::unexpected{client.error()};
    }
    if (client->version != protocol::k_protocol_version) {
        return make_unexpected(ErrorKind::Unsupported, "client runs a different protocol version");
    }
    if (client->credential != credential.kind()) {
        return make_unexpected(ErrorKind::Internal, "the credential does not match ClientHello");
    }

    HostHandshake handshake;
    HandshakeNonce nonce{};
    random_bytes(nonce);
    handshake.m_session_id = session_id(client->nonce, nonce);
    handshake.m_client_hello.assign(client_hello.begin(), client_hello.end());

    const auto generator = cpace::calculate_generator(
        credential.bytes(), channel_identifier(), handshake.m_session_id
    );
    handshake.m_scalar = cpace::sample_scalar();
    const auto share = cpace::public_share(handshake.m_scalar, generator);
    if (!share) {
        return make_unexpected(ErrorKind::Internal, "could not compute the host key share");
    }
    handshake.m_share = *share;
    handshake.m_hello = encode_handshake_message(
        HostHello{.version = protocol::k_protocol_version, .nonce = nonce, .share = *share}
    );
    return handshake;
}

Result<HostHandshake::Completion>
HostHandshake::on_client_proof(std::span<const std::byte> message) {
    if (m_finished) {
        return make_unexpected(ErrorKind::Internal, "unexpected ClientProof");
    }
    m_finished = true;

    auto decoded = decode_handshake_message(message);
    if (!decoded) {
        return std::unexpected{std::move(decoded.error())};
    }
    const auto* proof = std::get_if<ClientProof>(&*decoded);
    if (proof == nullptr) {
        return protocol_error("expected ClientProof");
    }
    const auto shared_point = cpace::scalar_mult_vfy(m_scalar, proof->share);
    if (!shared_point) {
        return protocol_error("the client sent an invalid key share");
    }

    auto keys = run_key_schedule(
        m_session_id, *shared_point, proof->share, m_client_hello, m_share, m_hello
    );
    if (!keys) {
        return std::unexpected{std::move(keys.error())};
    }
    if (!verify_tag(
            keys->client_confirmation, k_client_confirmation_message, proof->confirmation
        )) {
        return make_unexpected(ErrorKind::Authentication, "the client used a wrong PIN");
    }
    const HostProof host_proof{
        .confirmation = confirmation_tag(keys->host_confirmation, k_host_confirmation_message),
    };
    return Completion{
        .keys = std::move(keys->session),
        .proof = encode_handshake_message(host_proof),
    };
}

RejectReason reject_reason_for(const Error& error) noexcept {
    switch (error.kind()) {
        case ErrorKind::Authentication:
            return RejectReason::WrongPin;
        case ErrorKind::Unsupported:
            return RejectReason::VersionMismatch;
        case ErrorKind::Refused:
            return RejectReason::ResumeUnavailable;
        default:
            return RejectReason::ProtocolError;
    }
}

std::vector<std::byte> encode_reject(RejectReason reason) {
    return encode_handshake_message(Reject{.reason = reason});
}

} // namespace viewport::crypto

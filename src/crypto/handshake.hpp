// The Viewport session handshake: CPace over a credential (the six-digit PIN, or the resume key
// of an earlier session; see credential.hpp), then explicit key confirmation.
//
//   CI   = lv_cat("ViewportClient", "ViewportHost")
//   sid  = client nonce || host nonce
//   ADa  = the encoded ClientHello (which names the credential kind); ADb = the encoded
//          HostHello without its share
//   ISK  = CPace-ristretto255-SHA512(credential, CI, sid, Ya, ADa, Yb, ADb)
//   PRK  = HKDF-SHA-512-Extract(salt = "Viewport/1 session keys", ISK)
//   keys = HKDF-SHA-512-Expand(PRK, label): one per channel direction, one confirmation key
//          per role, and the resume key for the next reconnection
//   tags = HMAC-SHA-512-256(role confirmation key, role message)
//
// The host checks the client's tag before revealing its own, so a client with the wrong PIN
// learns only "wrong PIN", and every connection attempt tests exactly one guess. Any failure
// leaves the handshake object unusable.

#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "common/error.hpp"
#include "crypto/cpace.hpp"
#include "crypto/credential.hpp"
#include "crypto/handshake_messages.hpp"
#include "crypto/secure_channel.hpp"

namespace viewport::crypto {

/// The four channel keys of an established session, and the key that can resume it.
struct SessionKeys {
    Key client_to_host_control;
    Key host_to_client_control;
    Key client_to_host_datagram;
    Key host_to_client_datagram;
    Key resume; ///< The credential for reconnecting after this session's connection drops.
    Key bulk;   ///< The credential for this session's bulk connection.
};

/// Client side (CPace initiator).
class ClientHandshake {
public:
    /// Starts a handshake; send hello() first.
    [[nodiscard]] static Result<ClientHandshake> start(Credential credential);

    [[nodiscard]] std::span<const std::byte> hello() const noexcept { return m_hello; }

    /// Handles HostHello (or Reject) and returns the ClientProof to send.
    [[nodiscard]] Result<std::vector<std::byte>> on_host_hello(std::span<const std::byte> message);

    /// Handles HostProof (or Reject); on success the session is established.
    [[nodiscard]] Result<SessionKeys> on_host_proof(std::span<const std::byte> message);

private:
    enum class Stage : std::uint8_t {
        AwaitingHostHello,
        AwaitingHostProof,
        Finished, ///< Succeeded or failed; no further calls are accepted.
    };

    ClientHandshake(Credential credential, const HandshakeNonce& nonce);

    Credential m_credential;
    HandshakeNonce m_nonce;
    std::vector<std::byte> m_hello;
    Stage m_stage = Stage::AwaitingHostHello;
    SessionKeys m_session;
    Key m_host_confirmation_key;
};

/// Host side (CPace responder).
class HostHandshake {
public:
    struct Completion {
        SessionKeys keys;
        std::vector<std::byte> proof; ///< HostProof to send to the client.
    };

    /// Handles ClientHello with the credential of the kind it names (read it first with
    /// read_client_hello). On success send hello(). On failure send
    /// encode_reject(reject_reason_for(error)) and close.
    [[nodiscard]] static Result<HostHandshake>
    accept(const Credential& credential, std::span<const std::byte> client_hello);

    [[nodiscard]] std::span<const std::byte> hello() const noexcept { return m_hello; }

    /// Handles ClientProof. ErrorKind::Authentication means the client used a wrong PIN.
    [[nodiscard]] Result<Completion> on_client_proof(std::span<const std::byte> message);

private:
    HostHandshake() = default;

    cpace::Scalar m_scalar;
    cpace::Element m_share{};
    std::vector<std::byte> m_session_id;
    std::vector<std::byte> m_client_hello;
    std::vector<std::byte> m_hello;
    bool m_finished = false;
};

/// Host: parses a ClientHello so the host can pick the credential it names. Protocol errors
/// for anything that is not a well-formed ClientHello.
[[nodiscard]] Result<ClientHello> read_client_hello(std::span<const std::byte> message);

/// The Reject reason the host should send after a failed handshake step.
[[nodiscard]] RejectReason reject_reason_for(const Error& error) noexcept;

[[nodiscard]] std::vector<std::byte> encode_reject(RejectReason reason);

} // namespace viewport::crypto

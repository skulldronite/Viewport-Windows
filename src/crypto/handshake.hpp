// The Viewport session handshake: CPace over the six-digit PIN, then explicit key confirmation.
//
//   CI   = lv_cat("ViewportClient", "ViewportHost")
//   sid  = client nonce || host nonce
//   ADa  = the encoded ClientHello; ADb = the encoded HostHello without its share
//   ISK  = CPace-ristretto255-SHA512(PIN, CI, sid, Ya, ADa, Yb, ADb)
//   PRK  = HKDF-SHA-512-Extract(salt = "Viewport/1 session keys", ISK)
//   keys = HKDF-SHA-512-Expand(PRK, label): one per channel direction, one confirmation key
//          per role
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
#include "crypto/handshake_messages.hpp"
#include "crypto/pin.hpp"
#include "crypto/secure_channel.hpp"

namespace viewport::crypto {

/// The four channel keys of an established session.
struct SessionKeys {
    Key client_to_host_control;
    Key host_to_client_control;
    Key client_to_host_datagram;
    Key host_to_client_datagram;
};

/// Client side (CPace initiator).
class ClientHandshake {
public:
    /// Starts a handshake; send hello() first.
    [[nodiscard]] static Result<ClientHandshake> start(const Pin& pin);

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

    ClientHandshake(Pin pin, const HandshakeNonce& nonce);

    Pin m_pin;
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

    /// Handles ClientHello; on success send hello(). On failure send
    /// encode_reject(reject_reason_for(error)) and close.
    [[nodiscard]] static Result<HostHandshake>
    accept(const Pin& pin, std::span<const std::byte> client_hello);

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

/// The Reject reason the host should send after a failed handshake step.
[[nodiscard]] RejectReason reject_reason_for(const Error& error) noexcept;

[[nodiscard]] std::vector<std::byte> encode_reject(RejectReason reason);

} // namespace viewport::crypto

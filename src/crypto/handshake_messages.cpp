#include "crypto/handshake_messages.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <variant>
#include <vector>

#include "common/byte_io.hpp"
#include "common/error.hpp"
#include "protocol/constants.hpp"

namespace viewport::crypto {

namespace {

enum class HandshakeType : std::uint8_t {
    ClientHello = 1,
    HostHello = 2,
    ClientProof = 3,
    HostProof = 4,
    Reject = 5,
};

constexpr std::size_t k_host_hello_size = k_host_hello_header_size + cpace::k_element_size;
constexpr std::size_t k_client_proof_size = 1 + cpace::k_element_size + k_confirmation_size;
/// Largest handshake message; anything bigger is rejected before parsing.
constexpr std::size_t k_max_handshake_size = std::max(k_host_hello_size, k_client_proof_size);

void write_type(ByteWriter& writer, HandshakeType type) {
    writer.write(std::to_underlying(type));
}

void write_message(ByteWriter& writer, const ClientHello& message) {
    write_type(writer, HandshakeType::ClientHello);
    writer.write(protocol::k_magic);
    writer.write(message.version);
    writer.write(std::to_underlying(message.credential));
    writer.write_bytes(message.nonce);
}

void write_message(ByteWriter& writer, const HostHello& message) {
    write_type(writer, HandshakeType::HostHello);
    writer.write(protocol::k_magic);
    writer.write(message.version);
    writer.write_bytes(message.nonce);
    writer.write_bytes(message.share);
}

void write_message(ByteWriter& writer, const ClientProof& message) {
    write_type(writer, HandshakeType::ClientProof);
    writer.write_bytes(message.share);
    writer.write_bytes(message.confirmation);
}

void write_message(ByteWriter& writer, const HostProof& message) {
    write_type(writer, HandshakeType::HostProof);
    writer.write_bytes(message.confirmation);
}

void write_message(ByteWriter& writer, const Reject& message) {
    write_type(writer, HandshakeType::Reject);
    writer.write(std::to_underlying(message.reason));
}

/// Copies exactly N bytes into an array.
template <std::size_t N>
[[nodiscard]] std::optional<std::array<std::byte, N>> read_array(ByteReader& reader) {
    const auto bytes = reader.read_bytes(N);
    if (!bytes) {
        return std::nullopt;
    }
    std::array<std::byte, N> out{};
    std::ranges::copy(*bytes, out.begin());
    return out;
}

[[nodiscard]] bool read_magic(ByteReader& reader) {
    const auto magic = reader.read<std::uint32_t>();
    return magic && *magic == protocol::k_magic;
}

[[nodiscard]] std::optional<HandshakeMessage> read_client_hello(ByteReader& reader) {
    if (!read_magic(reader)) {
        return std::nullopt;
    }
    const auto version = reader.read<std::uint16_t>();
    const auto credential = reader.read<std::uint8_t>();
    const auto nonce = read_array<k_handshake_nonce_size>(reader);
    if (!version || !credential || !nonce) {
        return std::nullopt;
    }
    CredentialKind kind = CredentialKind::Pin;
    switch (*credential) {
        case std::to_underlying(CredentialKind::Pin):
            kind = CredentialKind::Pin;
            break;
        case std::to_underlying(CredentialKind::Resume):
            kind = CredentialKind::Resume;
            break;
        case std::to_underlying(CredentialKind::Bulk):
            kind = CredentialKind::Bulk;
            break;
        default:
            return std::nullopt;
    }
    return ClientHello{.version = *version, .credential = kind, .nonce = *nonce};
}

[[nodiscard]] std::optional<HandshakeMessage> read_host_hello(ByteReader& reader) {
    if (!read_magic(reader)) {
        return std::nullopt;
    }
    const auto version = reader.read<std::uint16_t>();
    const auto nonce = read_array<k_handshake_nonce_size>(reader);
    const auto share = read_array<cpace::k_element_size>(reader);
    if (!version || !nonce || !share) {
        return std::nullopt;
    }
    return HostHello{.version = *version, .nonce = *nonce, .share = *share};
}

[[nodiscard]] std::optional<HandshakeMessage> read_client_proof(ByteReader& reader) {
    const auto share = read_array<cpace::k_element_size>(reader);
    const auto confirmation = read_array<k_confirmation_size>(reader);
    if (!share || !confirmation) {
        return std::nullopt;
    }
    return ClientProof{.share = *share, .confirmation = *confirmation};
}

[[nodiscard]] std::optional<HandshakeMessage> read_host_proof(ByteReader& reader) {
    const auto confirmation = read_array<k_confirmation_size>(reader);
    if (!confirmation) {
        return std::nullopt;
    }
    return HostProof{.confirmation = *confirmation};
}

[[nodiscard]] std::optional<HandshakeMessage> read_reject(ByteReader& reader) {
    const auto raw = reader.read<std::uint8_t>();
    if (!raw) {
        return std::nullopt;
    }
    switch (*raw) {
        case std::to_underlying(RejectReason::WrongPin):
            return Reject{.reason = RejectReason::WrongPin};
        case std::to_underlying(RejectReason::VersionMismatch):
            return Reject{.reason = RejectReason::VersionMismatch};
        case std::to_underlying(RejectReason::Busy):
            return Reject{.reason = RejectReason::Busy};
        case std::to_underlying(RejectReason::LockedOut):
            return Reject{.reason = RejectReason::LockedOut};
        case std::to_underlying(RejectReason::ProtocolError):
            return Reject{.reason = RejectReason::ProtocolError};
        case std::to_underlying(RejectReason::ResumeUnavailable):
            return Reject{.reason = RejectReason::ResumeUnavailable};
        default:
            return std::nullopt;
    }
}

} // namespace

std::vector<std::byte> encode_handshake_message(const HandshakeMessage& message) {
    ByteWriter writer{k_max_handshake_size};
    std::visit([&writer](const auto& alternative) { write_message(writer, alternative); }, message);
    return std::move(writer).take();
}

Result<HandshakeMessage> decode_handshake_message(std::span<const std::byte> bytes) {
    if (bytes.size() > k_max_handshake_size) {
        return make_unexpected(ErrorKind::Protocol, "handshake message is too large");
    }
    ByteReader reader{bytes};
    const auto type = reader.read<std::uint8_t>();
    std::optional<HandshakeMessage> message;
    if (type) {
        switch (*type) {
            case std::to_underlying(HandshakeType::ClientHello):
                message = read_client_hello(reader);
                break;
            case std::to_underlying(HandshakeType::HostHello):
                message = read_host_hello(reader);
                break;
            case std::to_underlying(HandshakeType::ClientProof):
                message = read_client_proof(reader);
                break;
            case std::to_underlying(HandshakeType::HostProof):
                message = read_host_proof(reader);
                break;
            case std::to_underlying(HandshakeType::Reject):
                message = read_reject(reader);
                break;
            default:
                break;
        }
    }
    if (!message || !reader.empty()) {
        return make_unexpected(ErrorKind::Protocol, "malformed handshake message");
    }
    return *message;
}

} // namespace viewport::crypto

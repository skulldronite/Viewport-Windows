#include "crypto/handshake_messages.hpp"

#include <gtest/gtest.h>

#include <cstddef>
#include <vector>

#include "protocol/constants.hpp"

namespace viewport::crypto {
namespace {

[[nodiscard]] HandshakeNonce nonce_of(unsigned seed) {
    HandshakeNonce nonce{};
    for (std::size_t index = 0; index < nonce.size(); ++index) {
        nonce.at(index) = static_cast<std::byte>((seed + index) & 0xFFU);
    }
    return nonce;
}

[[nodiscard]] cpace::Element element_of(unsigned seed) {
    cpace::Element element{};
    element.fill(static_cast<std::byte>(seed & 0xFFU));
    return element;
}

TEST(HandshakeMessagesTest, EveryMessageRoundTrips) {
    const std::vector<HandshakeMessage> messages{
        ClientHello{.version = 1, .credential = CredentialKind::Pin, .nonce = nonce_of(1)},
        ClientHello{.version = 1, .credential = CredentialKind::Resume, .nonce = nonce_of(5)},
        HostHello{.version = 1, .nonce = nonce_of(2), .share = element_of(3)},
        ClientProof{.share = element_of(4), .confirmation = Confirmation{}},
        HostProof{.confirmation = Confirmation{}},
        Reject{.reason = RejectReason::LockedOut},
        Reject{.reason = RejectReason::ResumeUnavailable},
    };
    for (const auto& message : messages) {
        const auto decoded = decode_handshake_message(encode_handshake_message(message));
        ASSERT_TRUE(decoded.has_value()) << decoded.error().describe();
        EXPECT_EQ(*decoded, message);
    }
}

TEST(HandshakeMessagesTest, HelloStartsWithTypeAndMagic) {
    const auto encoded = encode_handshake_message(ClientHello{.version = 1, .nonce = nonce_of(0)});
    ASSERT_EQ(encoded.size(), 1U + 4U + 2U + 1U + k_handshake_nonce_size);
    EXPECT_EQ(encoded.at(0), std::byte{0x01});
    EXPECT_EQ(encoded.at(1), std::byte{'V'});
    EXPECT_EQ(encoded.at(2), std::byte{'P'});
    EXPECT_EQ(encoded.at(3), std::byte{'R'});
    EXPECT_EQ(encoded.at(4), std::byte{'T'});
    EXPECT_EQ(encoded.at(7), std::byte{0x01}); // the credential kind: PIN
}

TEST(HandshakeMessagesTest, RejectsUnknownCredentialKinds) {
    constexpr std::size_t k_credential_offset = 7;
    for (const auto kind : {std::byte{0x00}, std::byte{0x04}, std::byte{0xFF}}) {
        auto encoded = encode_handshake_message(ClientHello{.version = 1, .nonce = nonce_of(0)});
        encoded.at(k_credential_offset) = kind;
        EXPECT_FALSE(decode_handshake_message(encoded).has_value());
    }
}

TEST(HandshakeMessagesTest, LargestMessagesAreAccepted) {
    // Regression: the size limit once only covered HostHello, rejecting every ClientProof.
    const auto proof = encode_handshake_message(ClientProof{});
    EXPECT_EQ(proof.size(), 1U + cpace::k_element_size + k_confirmation_size);
    EXPECT_TRUE(decode_handshake_message(proof).has_value());
}

TEST(HandshakeMessagesTest, HostHelloHeaderSizeMatchesEncoding) {
    const auto encoded = encode_handshake_message(
        HostHello{.version = 1, .nonce = nonce_of(0), .share = element_of(0)}
    );
    EXPECT_EQ(encoded.size(), k_host_hello_header_size + cpace::k_element_size);
}

TEST(HandshakeMessagesTest, RejectsWrongMagic) {
    auto encoded = encode_handshake_message(ClientHello{.version = 1, .nonce = nonce_of(0)});
    encoded.at(1) = std::byte{'X'};
    EXPECT_FALSE(decode_handshake_message(encoded).has_value());
}

TEST(HandshakeMessagesTest, RejectsWrongSizesAndUnknownValues) {
    auto truncated = encode_handshake_message(HostProof{});
    truncated.pop_back();
    EXPECT_FALSE(decode_handshake_message(truncated).has_value());

    auto padded = encode_handshake_message(HostProof{});
    padded.push_back(std::byte{0});
    EXPECT_FALSE(decode_handshake_message(padded).has_value());

    EXPECT_FALSE(decode_handshake_message(std::vector<std::byte>{}).has_value());
    EXPECT_FALSE(decode_handshake_message(std::vector{std::byte{0x09}}).has_value());
    EXPECT_FALSE(
        decode_handshake_message(std::vector{std::byte{0x05}, std::byte{0x00}}).has_value()
    );
    EXPECT_FALSE(decode_handshake_message(std::vector<std::byte>(200)).has_value());
}

} // namespace
} // namespace viewport::crypto

#include "crypto/handshake.hpp"

#include <gtest/gtest.h>

#include <cstddef>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "crypto/credential.hpp"
#include "crypto/handshake_messages.hpp"
#include "crypto/pin.hpp"
#include "crypto/secure_channel.hpp"
#include "crypto/sodium.hpp"
#include "protocol/constants.hpp"

namespace viewport::crypto {
namespace {

[[nodiscard]] Credential pin_of(std::string_view digits) {
    auto pin = Pin::parse(digits);
    EXPECT_TRUE(pin.has_value());
    return Credential::from_pin(*pin);
}

/// Runs a full handshake; returns both sides' keys, or the error of the step that failed.
struct Outcome {
    std::optional<SessionKeys> client;
    std::optional<SessionKeys> host;
    std::optional<Error> client_error;
    std::optional<Error> host_error;
};

[[nodiscard]] Outcome run(Credential client_credential, const Credential& host_credential) {
    Outcome outcome;
    auto client = ClientHandshake::start(std::move(client_credential)).value();
    auto host = HostHandshake::accept(host_credential, client.hello()).value();
    auto proof = client.on_host_hello(host.hello()).value();
    auto completion = host.on_client_proof(proof);
    if (!completion) {
        outcome.host_error = completion.error();
        auto rejected = client.on_host_proof(encode_reject(reject_reason_for(completion.error())));
        outcome.client_error = rejected.error();
        return outcome;
    }
    auto keys = client.on_host_proof(completion->proof);
    if (!keys) {
        outcome.client_error = keys.error();
        return outcome;
    }
    outcome.client = std::move(*keys);
    outcome.host = std::move(completion->keys);
    return outcome;
}

/// True if a message sealed with `sealing` opens with `opening`.
[[nodiscard]] bool keys_match(Key sealing, Key opening) {
    StreamSealer sealer{std::move(sealing)};
    StreamOpener opener{std::move(opening)};
    const std::vector payload{std::byte{1}, std::byte{2}, std::byte{3}};
    const auto sealed = sealer.seal(payload);
    return sealed && opener.open(*sealed).has_value();
}

class HandshakeTest : public ::testing::Test {
protected:
    void SetUp() override { ASSERT_TRUE(initialise().has_value()); }
};

TEST_F(HandshakeTest, MatchingPinsEstablishInteroperableKeys) {
    auto outcome = run(pin_of("246810"), pin_of("246810"));
    ASSERT_TRUE(outcome.client.has_value());
    ASSERT_TRUE(outcome.host.has_value());
    auto& client = *outcome.client;
    auto& host = *outcome.host;
    EXPECT_TRUE(
        keys_match(std::move(client.client_to_host_control), std::move(host.client_to_host_control))
    );
    EXPECT_TRUE(
        keys_match(std::move(host.host_to_client_control), std::move(client.host_to_client_control))
    );
    EXPECT_TRUE(keys_match(
        std::move(client.client_to_host_datagram), std::move(host.client_to_host_datagram)
    ));
    EXPECT_TRUE(keys_match(
        std::move(host.host_to_client_datagram), std::move(client.host_to_client_datagram)
    ));
    EXPECT_TRUE(constant_time_equal(client.resume.bytes(), host.resume.bytes()));
}

TEST_F(HandshakeTest, EveryChannelGetsADistinctKey) {
    auto outcome = run(pin_of("246810"), pin_of("246810"));
    ASSERT_TRUE(outcome.client.has_value());
    const auto& keys = *outcome.client;
    EXPECT_FALSE(constant_time_equal(
        keys.client_to_host_control.bytes(), keys.host_to_client_control.bytes()
    ));
    EXPECT_FALSE(constant_time_equal(
        keys.client_to_host_control.bytes(), keys.client_to_host_datagram.bytes()
    ));
    EXPECT_FALSE(constant_time_equal(
        keys.host_to_client_datagram.bytes(), keys.client_to_host_datagram.bytes()
    ));
    EXPECT_FALSE(constant_time_equal(keys.resume.bytes(), keys.client_to_host_control.bytes()));
    EXPECT_FALSE(constant_time_equal(keys.resume.bytes(), keys.host_to_client_datagram.bytes()));
}

TEST_F(HandshakeTest, WrongPinIsReportedToBothSides) {
    const auto outcome = run(pin_of("111111"), pin_of("111112"));
    ASSERT_TRUE(outcome.host_error.has_value());
    ASSERT_TRUE(outcome.client_error.has_value());
    EXPECT_EQ(outcome.host_error->kind(), ErrorKind::Authentication);
    EXPECT_EQ(outcome.client_error->kind(), ErrorKind::Authentication);
    EXPECT_FALSE(outcome.client.has_value());
    EXPECT_FALSE(outcome.host.has_value());
}

TEST_F(HandshakeTest, ResumeKeyOfASessionOpensTheNextOne) {
    auto first = run(pin_of("246810"), pin_of("246810"));
    ASSERT_TRUE(first.client.has_value());
    ASSERT_TRUE(first.host.has_value());

    auto resumed =
        run(Credential::from_resume_key(first.client->resume),
            Credential::from_resume_key(first.host->resume));
    ASSERT_TRUE(resumed.client.has_value());
    ASSERT_TRUE(resumed.host.has_value());
    EXPECT_TRUE(keys_match(
        std::move(resumed.client->client_to_host_control),
        std::move(resumed.host->client_to_host_control)
    ));
    // Each session produces the next resume key: an old one is never needed twice.
    EXPECT_FALSE(constant_time_equal(resumed.client->resume.bytes(), first.client->resume.bytes()));
}

TEST_F(HandshakeTest, WrongResumeKeyFailsLikeAWrongPin) {
    auto first = run(pin_of("246810"), pin_of("246810"));
    auto other = run(pin_of("135790"), pin_of("135790"));
    ASSERT_TRUE(first.client.has_value());
    ASSERT_TRUE(other.host.has_value());

    const auto outcome =
        run(Credential::from_resume_key(first.client->resume),
            Credential::from_resume_key(other.host->resume));
    ASSERT_TRUE(outcome.host_error.has_value());
    EXPECT_EQ(outcome.host_error->kind(), ErrorKind::Authentication);
    EXPECT_FALSE(outcome.client.has_value());
}

TEST_F(HandshakeTest, HostReadsWhichCredentialTheClientUses) {
    auto first = run(pin_of("246810"), pin_of("246810"));
    ASSERT_TRUE(first.client.has_value());
    const auto by_pin = ClientHandshake::start(pin_of("123456")).value();
    const auto by_resume =
        ClientHandshake::start(Credential::from_resume_key(first.client->resume)).value();
    EXPECT_EQ(read_client_hello(by_pin.hello()).value().credential, CredentialKind::Pin);
    EXPECT_EQ(read_client_hello(by_resume.hello()).value().credential, CredentialKind::Resume);
    EXPECT_FALSE(read_client_hello(encode_reject(RejectReason::Busy)).has_value());

    // Answering with the other kind of credential is a programming error, never a handshake.
    const auto mismatched = HostHandshake::accept(pin_of("123456"), by_resume.hello());
    ASSERT_FALSE(mismatched.has_value());
    EXPECT_EQ(mismatched.error().kind(), ErrorKind::Internal);
}

TEST_F(HandshakeTest, HostRejectsOtherProtocolVersions) {
    const auto hello = encode_handshake_message(
        ClientHello{.version = protocol::k_protocol_version + 1, .nonce = HandshakeNonce{}}
    );
    const auto accepted = HostHandshake::accept(pin_of("123456"), hello);
    ASSERT_FALSE(accepted.has_value());
    EXPECT_EQ(accepted.error().kind(), ErrorKind::Unsupported);
    EXPECT_EQ(reject_reason_for(accepted.error()), RejectReason::VersionMismatch);
}

TEST_F(HandshakeTest, ClientRejectsTheNeutralElementAsHostShare) {
    auto client = ClientHandshake::start(pin_of("123456")).value();
    const auto hello = encode_handshake_message(
        HostHello{
            .version = protocol::k_protocol_version,
            .nonce = HandshakeNonce{},
            .share = cpace::Element{},
        }
    );
    const auto proof = client.on_host_hello(hello);
    ASSERT_FALSE(proof.has_value());
    EXPECT_EQ(proof.error().kind(), ErrorKind::Protocol);
}

TEST_F(HandshakeTest, HostRejectsTheNeutralElementAsClientShare) {
    const auto client = ClientHandshake::start(pin_of("123456")).value();
    auto host = HostHandshake::accept(pin_of("123456"), client.hello()).value();
    const auto forged = encode_handshake_message(ClientProof{});
    const auto completion = host.on_client_proof(forged);
    ASSERT_FALSE(completion.has_value());
    EXPECT_EQ(completion.error().kind(), ErrorKind::Protocol);
}

TEST_F(HandshakeTest, ClientDetectsATamperedHostProof) {
    auto client = ClientHandshake::start(pin_of("654321")).value();
    auto host = HostHandshake::accept(pin_of("654321"), client.hello()).value();
    auto completion = host.on_client_proof(client.on_host_hello(host.hello()).value()).value();
    completion.proof.back() ^= std::byte{0x01};
    const auto keys = client.on_host_proof(completion.proof);
    ASSERT_FALSE(keys.has_value());
    EXPECT_EQ(keys.error().kind(), ErrorKind::Authentication);
}

TEST_F(HandshakeTest, TamperingWithTheClientHelloBreaksTheHandshake) {
    auto client = ClientHandshake::start(pin_of("654321")).value();
    std::vector<std::byte> altered(client.hello().begin(), client.hello().end());
    altered.back() ^= std::byte{0x01}; // a man in the middle changes the client nonce
    auto host = HostHandshake::accept(pin_of("654321"), altered).value();
    const auto completion = host.on_client_proof(client.on_host_hello(host.hello()).value());
    EXPECT_FALSE(completion.has_value());
}

TEST_F(HandshakeTest, CallsOutOfOrderOrAfterFailureAreRefused) {
    auto client = ClientHandshake::start(pin_of("135790")).value();
    EXPECT_FALSE(client.on_host_proof(encode_handshake_message(HostProof{})).has_value());

    auto host = HostHandshake::accept(pin_of("135790"), client.hello()).value();
    EXPECT_FALSE(client.on_host_hello(std::vector<std::byte>{}).has_value()); // fails...
    EXPECT_FALSE(client.on_host_hello(host.hello()).has_value());             // ...for good

    const auto garbage = encode_handshake_message(ClientProof{});
    EXPECT_FALSE(host.on_client_proof(garbage).has_value());
    EXPECT_FALSE(host.on_client_proof(garbage).has_value());
}

TEST_F(HandshakeTest, ClientReportsHostRejections) {
    auto busy = ClientHandshake::start(pin_of("135790")).value();
    const auto result = busy.on_host_hello(encode_reject(RejectReason::Busy));
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().kind(), ErrorKind::Closed);

    auto late = ClientHandshake::start(pin_of("135790")).value();
    const auto refused = late.on_host_hello(encode_reject(RejectReason::ResumeUnavailable));
    ASSERT_FALSE(refused.has_value());
    EXPECT_EQ(refused.error().kind(), ErrorKind::Refused);
    EXPECT_EQ(reject_reason_for(refused.error()), RejectReason::ResumeUnavailable);
}

} // namespace
} // namespace viewport::crypto

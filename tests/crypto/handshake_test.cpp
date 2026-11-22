#include "crypto/handshake.hpp"

#include <gtest/gtest.h>

#include <cstddef>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "crypto/handshake_messages.hpp"
#include "crypto/pin.hpp"
#include "crypto/secure_channel.hpp"
#include "crypto/sodium.hpp"
#include "protocol/constants.hpp"

namespace viewport::crypto {
namespace {

[[nodiscard]] Pin pin_of(std::string_view digits) {
    auto pin = Pin::parse(digits);
    EXPECT_TRUE(pin.has_value());
    return *pin;
}

/// Runs a full handshake; returns both sides' keys, or the error of the step that failed.
struct Outcome {
    std::optional<SessionKeys> client;
    std::optional<SessionKeys> host;
    std::optional<Error> client_error;
    std::optional<Error> host_error;
};

[[nodiscard]] Outcome run(const Pin& client_pin, const Pin& host_pin) {
    Outcome outcome;
    auto client = ClientHandshake::start(client_pin).value();
    auto host = HostHandshake::accept(host_pin, client.hello()).value();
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
    const auto pin = pin_of("654321");
    auto client = ClientHandshake::start(pin).value();
    auto host = HostHandshake::accept(pin, client.hello()).value();
    auto completion = host.on_client_proof(client.on_host_hello(host.hello()).value()).value();
    completion.proof.back() ^= std::byte{0x01};
    const auto keys = client.on_host_proof(completion.proof);
    ASSERT_FALSE(keys.has_value());
    EXPECT_EQ(keys.error().kind(), ErrorKind::Authentication);
}

TEST_F(HandshakeTest, TamperingWithTheClientHelloBreaksTheHandshake) {
    const auto pin = pin_of("654321");
    auto client = ClientHandshake::start(pin).value();
    std::vector<std::byte> altered(client.hello().begin(), client.hello().end());
    altered.back() ^= std::byte{0x01}; // a man in the middle changes the client nonce
    auto host = HostHandshake::accept(pin, altered).value();
    const auto completion = host.on_client_proof(client.on_host_hello(host.hello()).value());
    EXPECT_FALSE(completion.has_value());
}

TEST_F(HandshakeTest, CallsOutOfOrderOrAfterFailureAreRefused) {
    const auto pin = pin_of("135790");
    auto client = ClientHandshake::start(pin).value();
    EXPECT_FALSE(client.on_host_proof(encode_handshake_message(HostProof{})).has_value());

    auto host = HostHandshake::accept(pin, client.hello()).value();
    EXPECT_FALSE(client.on_host_hello(std::vector<std::byte>{}).has_value()); // fails...
    EXPECT_FALSE(client.on_host_hello(host.hello()).has_value());             // ...for good

    const auto garbage = encode_handshake_message(ClientProof{});
    EXPECT_FALSE(host.on_client_proof(garbage).has_value());
    EXPECT_FALSE(host.on_client_proof(garbage).has_value());
}

TEST_F(HandshakeTest, ClientReportsHostRejections) {
    const auto pin = pin_of("135790");
    auto busy = ClientHandshake::start(pin).value();
    const auto result = busy.on_host_hello(encode_reject(RejectReason::Busy));
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().kind(), ErrorKind::Closed);
}

} // namespace
} // namespace viewport::crypto

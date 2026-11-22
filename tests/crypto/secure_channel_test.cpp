#include "crypto/secure_channel.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

#include "crypto/sodium.hpp"
#include "protocol/constants.hpp"

namespace viewport::crypto {
namespace {

/// Two Key objects holding the same random bytes (one per side of a channel).
struct KeyPair {
    Key sender;
    Key receiver;
};

[[nodiscard]] KeyPair shared_key() {
    std::array<std::byte, k_key_size> bytes{};
    random_bytes(bytes);
    KeyPair pair{.sender = Key{bytes}, .receiver = Key{bytes}};
    secure_zero(bytes);
    return pair;
}

[[nodiscard]] std::vector<std::byte> message(std::size_t size, unsigned seed) {
    std::vector<std::byte> bytes(size);
    for (std::size_t index = 0; index < size; ++index) {
        bytes.at(index) = static_cast<std::byte>((index * 31U + seed) & 0xFFU);
    }
    return bytes;
}

class SecureChannelTest : public ::testing::Test {
protected:
    void SetUp() override { ASSERT_TRUE(initialise().has_value()); }
};

TEST_F(SecureChannelTest, StreamRoundTripsInOrder) {
    auto keys = shared_key();
    StreamSealer sealer{std::move(keys.sender)};
    StreamOpener opener{std::move(keys.receiver)};
    for (unsigned seed = 0; seed < 5; ++seed) {
        const auto plaintext = message(100 + seed, seed);
        const auto sealed = sealer.seal(plaintext);
        ASSERT_TRUE(sealed.has_value());
        EXPECT_EQ(sealed->size(), plaintext.size() + k_tag_size);
        const auto opened = opener.open(*sealed);
        ASSERT_TRUE(opened.has_value()) << opened.error().describe();
        EXPECT_EQ(*opened, plaintext);
    }
}

TEST_F(SecureChannelTest, StreamRejectsTamperingAndStaysFailed) {
    auto keys = shared_key();
    StreamSealer sealer{std::move(keys.sender)};
    StreamOpener opener{std::move(keys.receiver)};
    auto first = sealer.seal(message(10, 1)).value();
    const auto second = sealer.seal(message(10, 2)).value();

    first.at(3) ^= std::byte{0x01};
    const auto tampered = opener.open(first);
    ASSERT_FALSE(tampered.has_value());
    EXPECT_EQ(tampered.error().kind(), ErrorKind::Authentication);
    EXPECT_FALSE(opener.open(second).has_value()); // the stream is no longer trusted
}

TEST_F(SecureChannelTest, StreamRejectsReorderingAndReplay) {
    auto keys = shared_key();
    StreamSealer sealer{std::move(keys.sender)};
    const auto first = sealer.seal(message(8, 1)).value();
    const auto second = sealer.seal(message(8, 2)).value();

    StreamOpener reordered{shared_key().receiver};
    EXPECT_FALSE(reordered.open(second).has_value());

    StreamOpener replayed{std::move(keys.receiver)};
    EXPECT_TRUE(replayed.open(first).has_value());
    EXPECT_FALSE(replayed.open(first).has_value());
}

TEST_F(SecureChannelTest, StreamRejectsWrongKeyAndTruncation) {
    StreamSealer sealer{shared_key().sender};
    const auto sealed = sealer.seal(message(20, 3)).value();

    StreamOpener wrong_key{shared_key().receiver};
    EXPECT_FALSE(wrong_key.open(sealed).has_value());

    StreamOpener truncated{shared_key().receiver};
    EXPECT_FALSE(truncated.open(std::span{sealed}.first(k_tag_size - 1)).has_value());
}

TEST_F(SecureChannelTest, StreamRejectsOversizedPlaintext) {
    StreamSealer sealer{shared_key().sender};
    const auto too_large = message(protocol::k_max_control_message_size + 1, 0);
    EXPECT_FALSE(sealer.seal(too_large).has_value());
}

TEST_F(SecureChannelTest, DatagramRoundTripsWithTypeInTheClear) {
    auto keys = shared_key();
    DatagramSealer sealer{std::move(keys.sender)};
    DatagramOpener opener{std::move(keys.receiver)};
    const auto payload = message(1000, 7);
    const auto sealed = sealer.seal(0x42, payload).value();
    EXPECT_EQ(sealed.size(), payload.size() + k_datagram_overhead);
    EXPECT_EQ(sealed.front(), std::byte{0x42});

    const auto opened = opener.open(sealed);
    ASSERT_TRUE(opened.has_value());
    EXPECT_EQ(opened->type, 0x42);
    EXPECT_EQ(opened->payload, payload);
}

TEST_F(SecureChannelTest, DatagramsMayArriveOutOfOrderButOnlyOnce) {
    auto keys = shared_key();
    DatagramSealer sealer{std::move(keys.sender)};
    DatagramOpener opener{std::move(keys.receiver)};
    const auto first = sealer.seal(1, message(10, 1)).value();
    const auto second = sealer.seal(1, message(10, 2)).value();

    EXPECT_TRUE(opener.open(second).has_value());
    EXPECT_TRUE(opener.open(first).has_value());
    EXPECT_FALSE(opener.open(first).has_value());
    EXPECT_FALSE(opener.open(second).has_value());
}

TEST_F(SecureChannelTest, DatagramRejectsTamperingWithAnyPart) {
    auto keys = shared_key();
    DatagramSealer sealer{std::move(keys.sender)};
    DatagramOpener opener{std::move(keys.receiver)};
    const auto genuine = sealer.seal(3, message(50, 9)).value();

    for (const std::size_t position : {std::size_t{0}, std::size_t{4}, std::size_t{20}}) {
        auto tampered = genuine;
        tampered.at(position) ^= std::byte{0x80};
        EXPECT_FALSE(opener.open(tampered).has_value()) << position;
    }
    auto tag_flipped = genuine;
    tag_flipped.back() ^= std::byte{0x01};
    EXPECT_FALSE(opener.open(tag_flipped).has_value());
    EXPECT_FALSE(opener.open(std::span{genuine}.first(k_datagram_overhead - 1)).has_value());

    // A forged datagram must not burn the genuine one's counter.
    EXPECT_TRUE(opener.open(genuine).has_value());
}

TEST_F(SecureChannelTest, DatagramSizeLimitIsEnforced) {
    DatagramSealer sealer{shared_key().sender};
    const std::size_t largest = protocol::k_max_datagram_size - k_datagram_overhead;
    EXPECT_TRUE(sealer.seal(1, message(largest, 0)).has_value());
    EXPECT_FALSE(sealer.seal(1, message(largest + 1, 0)).has_value());
}

} // namespace
} // namespace viewport::crypto

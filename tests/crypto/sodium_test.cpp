#include "crypto/sodium.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

#include "crypto/secret.hpp"

namespace viewport::crypto {
namespace {

[[nodiscard]] bool all_zero(std::span<const std::byte> bytes) {
    return std::ranges::all_of(bytes, [](std::byte value) { return value == std::byte{0}; });
}

class SodiumTest : public ::testing::Test {
protected:
    void SetUp() override { ASSERT_TRUE(initialise().has_value()); }
};

TEST_F(SodiumTest, InitialiseIsIdempotent) {
    EXPECT_TRUE(initialise().has_value());
    EXPECT_TRUE(initialise().has_value());
}

TEST_F(SodiumTest, SecureZeroClearsEveryByte) {
    std::array<std::byte, 16> bytes{};
    bytes.fill(std::byte{0xAB});
    secure_zero(bytes);
    EXPECT_TRUE(all_zero(bytes));
}

TEST_F(SodiumTest, RandomBytesAreNotAllZero) {
    std::array<std::byte, 32> bytes{};
    random_bytes(bytes);
    EXPECT_FALSE(all_zero(bytes));
}

TEST_F(SodiumTest, RandomBelowStaysInRange) {
    for (int i = 0; i < 1000; ++i) {
        EXPECT_LT(random_below(7), 7U);
    }
    EXPECT_EQ(random_below(1), 0U);
}

TEST_F(SodiumTest, ConstantTimeEqualComparesContentAndSize) {
    const std::array a{std::byte{1}, std::byte{2}, std::byte{3}};
    const std::array b{std::byte{1}, std::byte{2}, std::byte{3}};
    const std::array c{std::byte{1}, std::byte{2}, std::byte{4}};
    EXPECT_TRUE(constant_time_equal(a, b));
    EXPECT_FALSE(constant_time_equal(a, c));
    EXPECT_FALSE(constant_time_equal(a, std::span<const std::byte>{b}.first(2)));
}

TEST_F(SodiumTest, SecretStartsZeroedAndCopiesInput) {
    const Secret<4> empty;
    EXPECT_TRUE(all_zero(empty.bytes()));

    const std::array input{std::byte{9}, std::byte{8}, std::byte{7}, std::byte{6}};
    const Secret<4> secret{input};
    EXPECT_TRUE(std::ranges::equal(secret.bytes(), input));
}

TEST_F(SodiumTest, MovingASecretWipesTheSource) {
    const std::array input{std::byte{9}, std::byte{8}, std::byte{7}, std::byte{6}};
    Secret<4> source{input};
    const Secret<4> destination{std::move(source)};
    EXPECT_TRUE(std::ranges::equal(destination.bytes(), input));
    // Verifying the moved-from state is the point of this test.
    // NOLINTNEXTLINE(bugprone-use-after-move,clang-analyzer-cplusplus.Move)
    EXPECT_TRUE(all_zero(source.bytes()));
}

TEST_F(SodiumTest, SecretBufferKeepsContentWhileGrowing) {
    SecretBuffer buffer{2};
    std::vector<std::byte> expected;
    for (unsigned value = 0; value < 300; ++value) {
        buffer.append(static_cast<std::byte>(value & 0xFFU));
        expected.push_back(static_cast<std::byte>(value & 0xFFU));
    }
    EXPECT_TRUE(std::ranges::equal(buffer.bytes(), expected));
}

TEST_F(SodiumTest, MovingASecretBufferEmptiesTheSource) {
    SecretBuffer source;
    source.append(std::array{std::byte{1}, std::byte{2}});
    const SecretBuffer destination{std::move(source)};
    EXPECT_EQ(destination.size(), 2U);
    // Verifying the moved-from state is the point of this test.
    // NOLINTNEXTLINE(bugprone-use-after-move,clang-analyzer-cplusplus.Move)
    EXPECT_EQ(source.size(), 0U);
}

} // namespace
} // namespace viewport::crypto

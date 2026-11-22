// CPace tests against draft-irtf-cfrg-cpace-21, Appendix B.3 (CPACE-RISTR255-SHA512).

#include "crypto/cpace.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "crypto/secret.hpp"
#include "crypto/sodium.hpp"

namespace viewport::crypto::cpace {
namespace {

[[nodiscard]] std::vector<std::byte> from_hex(std::string_view hex) {
    const auto nibble = [](char c) -> unsigned {
        if (c >= '0' && c <= '9') {
            return static_cast<unsigned>(c - '0');
        }
        return static_cast<unsigned>(c - 'a') + 10U;
    };
    std::vector<std::byte> bytes;
    for (std::size_t index = 0; index + 1 < hex.size(); index += 2) {
        bytes.push_back(
            static_cast<std::byte>((nibble(hex.at(index)) << 4U) | nibble(hex.at(index + 1)))
        );
    }
    return bytes;
}

[[nodiscard]] std::span<const std::byte> text(std::string_view value) {
    return std::as_bytes(std::span{value.data(), value.size()});
}

template <std::size_t N>
[[nodiscard]] Secret<N> secret_from_hex(std::string_view hex) {
    const auto bytes = from_hex(hex);
    return Secret<N>{std::span<const std::byte, N>{bytes.data(), N}};
}

template <std::size_t N>
[[nodiscard]] std::span<const std::byte, N> fixed(const std::vector<std::byte>& bytes) {
    return std::span<const std::byte, N>{bytes.data(), N};
}

// --- Appendix B.3 inputs ----------------------------------------------------------------------
constexpr std::string_view k_prs = "Password";
constexpr std::string_view k_ci_hex = "0b415f696e69746961746f720b425f726573706f6e646572";
constexpr std::string_view k_sid_hex = "7e4b4791d6a8ef019b936c79fb7f2c57";
constexpr std::string_view k_ada = "ADa";
constexpr std::string_view k_adb = "ADb";
constexpr std::string_view k_ya_hex =
    "da3d23700a9e5699258aef94dc060dfda5ebb61f02a5ea77fad53f4ff0976d08";
constexpr std::string_view k_yb_hex =
    "d2316b454718c35362d83d69df6320f38578ed5984651435e2949762d900b80d";

// --- Appendix B.3 outputs ---------------------------------------------------------------------
constexpr std::string_view k_generator_string_hex =
    "11435061636552697374726574746f3235350850617373776f726464"
    "00000000000000000000000000000000000000000000000000000000"
    "00000000000000000000000000000000000000000000000000000000"
    "00000000000000000000000000000000000000000000000000000000"
    "00000000000000000000000000000000180b415f696e69746961746f"
    "720b425f726573706f6e646572107e4b4791d6a8ef019b936c79fb7f"
    "2c57";
constexpr std::string_view k_g_hex =
    "222b6b195fe84b1652badb6f6a3ae3d24341e7306967f0b8115b40d5698c7e56";
constexpr std::string_view k_ya_share_hex =
    "d6bac480f2c386c394efc7c47adb9925dcd2630b64f240c50f8d0eec482b9157";
constexpr std::string_view k_yb_share_hex =
    "3ea7e0b19560d7c0b0f5734f63b955286dfa8232b5ebe63324e2d9e7433f7258";
constexpr std::string_view k_k_hex =
    "80b69a8a76457ab6a4d7f887a4bf6b55a2f80ac19c333f917a05fc9887c8b40f";
constexpr std::string_view k_isk_ir_hex = "b69effbf61b51d56401c0f65601abe428de8206feaaf0e32198896dc"
                                          "ae7b35cd2b38950a39dfd5d4a79164614c2984f7daa460b588c1e80c"
                                          "3fa2068af7900447";

// --- Appendix B.3.10 / B.3.11 -----------------------------------------------------------------
constexpr std::string_view k_s_hex =
    "7cd0e075fa7955ba52c02759a6c90dbbfc10e6d40aea8d283e407d88cf538a05";
constexpr std::string_view k_x_hex =
    "2c3c6b8c4f3800e7aef6864025b4ed79bd599117e427c41bd47d93d654b4a51c";
constexpr std::string_view k_s_times_x_hex =
    "7c13645fe790a468f62c39beb7388e541d8405d1ade69d1778c5fe3e7f6b600e";
constexpr std::string_view k_invalid_y_hex =
    "2b3c6b8c4f3800e7aef6864025b4ed79bd599117e427c41bd47d93d654b4a51c";

class CpaceTest : public ::testing::Test {
protected:
    void SetUp() override { ASSERT_TRUE(initialise().has_value()); }
};

TEST_F(CpaceTest, TranscribedVectorsHaveThePrintedLengths) {
    EXPECT_EQ(from_hex(k_generator_string_hex).size(), 170U);
    EXPECT_EQ(from_hex(k_isk_ir_hex).size(), 64U);
    for (const auto hex : {k_g_hex, k_ya_hex, k_yb_hex, k_ya_share_hex, k_yb_share_hex, k_k_hex}) {
        EXPECT_EQ(from_hex(hex).size(), 32U) << hex;
    }
}

TEST_F(CpaceTest, LvCatMatchesTheDraftExamples) {
    EXPECT_EQ(lv_cat({text("")}), from_hex("00"));
    EXPECT_EQ(lv_cat({text("1234")}), from_hex("0431323334"));
    EXPECT_EQ(
        lv_cat({text("1234"), text("5"), text(""), text("678")}),
        from_hex("043132333401350003363738")
    );

    std::array<std::byte, 128> counting{};
    for (std::size_t index = 0; index < counting.size(); ++index) {
        counting.at(index) = static_cast<std::byte>(index);
    }
    const auto prefixed = lv_cat({counting});
    ASSERT_EQ(prefixed.size(), 130U);
    EXPECT_TRUE(std::ranges::equal(std::span{prefixed}.first(5), from_hex("8001000102")));
}

TEST_F(CpaceTest, GeneratorStringMatchesVector) {
    const auto result = generator_string(text(k_prs), from_hex(k_ci_hex), from_hex(k_sid_hex));
    EXPECT_TRUE(std::ranges::equal(result.bytes(), from_hex(k_generator_string_hex)));
}

TEST_F(CpaceTest, GeneratorMatchesVector) {
    const auto g = calculate_generator(text(k_prs), from_hex(k_ci_hex), from_hex(k_sid_hex));
    EXPECT_TRUE(std::ranges::equal(g.bytes(), from_hex(k_g_hex)));
}

TEST_F(CpaceTest, SharesSecretPointAndIskMatchVectors) {
    const auto g = calculate_generator(text(k_prs), from_hex(k_ci_hex), from_hex(k_sid_hex));
    const auto ya = secret_from_hex<k_scalar_size>(k_ya_hex);
    const auto yb = secret_from_hex<k_scalar_size>(k_yb_hex);

    const auto share_a = public_share(ya, g);
    const auto share_b = public_share(yb, g);
    ASSERT_TRUE(share_a.has_value());
    ASSERT_TRUE(share_b.has_value());
    EXPECT_TRUE(std::ranges::equal(*share_a, from_hex(k_ya_share_hex)));
    EXPECT_TRUE(std::ranges::equal(*share_b, from_hex(k_yb_share_hex)));

    const auto k_from_a = scalar_mult_vfy(ya, *share_b);
    const auto k_from_b = scalar_mult_vfy(yb, *share_a);
    ASSERT_TRUE(k_from_a.has_value());
    ASSERT_TRUE(k_from_b.has_value());
    EXPECT_TRUE(std::ranges::equal(k_from_a->bytes(), from_hex(k_k_hex)));
    EXPECT_TRUE(std::ranges::equal(k_from_b->bytes(), from_hex(k_k_hex)));

    const auto sid = from_hex(k_sid_hex);
    const auto isk = derive_isk(sid, *k_from_a, *share_a, text(k_ada), *share_b, text(k_adb));
    EXPECT_TRUE(std::ranges::equal(isk.bytes(), from_hex(k_isk_ir_hex)));
}

TEST_F(CpaceTest, ScalarMultVfyMatchesValidVector) {
    const auto s = secret_from_hex<k_scalar_size>(k_s_hex);
    const auto x = from_hex(k_x_hex);
    const auto product = scalar_mult_vfy(s, fixed<k_element_size>(x));
    ASSERT_TRUE(product.has_value());
    EXPECT_TRUE(std::ranges::equal(product->bytes(), from_hex(k_s_times_x_hex)));
}

TEST_F(CpaceTest, ScalarMultVfyRejectsInvalidEncodingAndNeutralElement) {
    const auto s = secret_from_hex<k_scalar_size>(k_s_hex);
    const auto invalid = from_hex(k_invalid_y_hex);
    const std::array<std::byte, k_element_size> neutral{};
    EXPECT_FALSE(scalar_mult_vfy(s, fixed<k_element_size>(invalid)).has_value());
    EXPECT_FALSE(scalar_mult_vfy(s, neutral).has_value());
}

TEST_F(CpaceTest, RandomPartiesAgreeOnlyWithTheSamePassword) {
    const auto sid = from_hex(k_sid_hex);
    const auto ci = from_hex(k_ci_hex);
    const auto run = [&](std::string_view password_a, std::string_view password_b) {
        const auto ga = calculate_generator(text(password_a), ci, sid);
        const auto gb = calculate_generator(text(password_b), ci, sid);
        const auto ya = sample_scalar();
        const auto yb = sample_scalar();
        const auto share_a = public_share(ya, ga);
        const auto share_b = public_share(yb, gb);
        EXPECT_TRUE(share_a.has_value() && share_b.has_value());
        const auto ka = scalar_mult_vfy(ya, *share_b);
        const auto kb = scalar_mult_vfy(yb, *share_a);
        EXPECT_TRUE(ka.has_value() && kb.has_value());
        const auto isk_a = derive_isk(sid, *ka, *share_a, text(k_ada), *share_b, text(k_adb));
        const auto isk_b = derive_isk(sid, *kb, *share_a, text(k_ada), *share_b, text(k_adb));
        return constant_time_equal(isk_a.bytes(), isk_b.bytes());
    };
    EXPECT_TRUE(run("123456", "123456"));
    EXPECT_FALSE(run("123456", "123457"));
}

} // namespace
} // namespace viewport::crypto::cpace

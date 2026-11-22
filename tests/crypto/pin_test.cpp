#include "crypto/pin.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <set>
#include <string>
#include <string_view>

namespace viewport::crypto {
namespace {

TEST(PinTest, GeneratedPinIsSixAsciiDigits) {
    const auto pin = Pin::generate();
    ASSERT_TRUE(pin.has_value()) << pin.error().describe();
    EXPECT_EQ(pin->digits().size(), k_pin_digits);
    EXPECT_TRUE(std::ranges::all_of(pin->digits(), [](char c) { return c >= '0' && c <= '9'; }));
    EXPECT_EQ(pin->bytes().size(), k_pin_digits);
}

TEST(PinTest, GeneratedPinsVary) {
    std::set<std::string> seen;
    for (int i = 0; i < 200; ++i) {
        const auto pin = Pin::generate();
        ASSERT_TRUE(pin.has_value());
        seen.emplace(pin->digits());
    }
    // 200 draws from a million values collide rarely; a broken generator collides always.
    EXPECT_GT(seen.size(), 190U);
}

TEST(PinTest, ParsesSixDigitsWithOptionalSpaces) {
    for (const std::string_view text : {"123456", "123 456", " 000001 ", "9 9 9 9 9 9"}) {
        const auto pin = Pin::parse(text);
        ASSERT_TRUE(pin.has_value()) << text;
        std::string expected{text};
        std::erase(expected, ' ');
        EXPECT_EQ(pin->digits(), expected);
    }
}

TEST(PinTest, RejectsAnythingElse) {
    for (const std::string_view text : {
             "",
             "12345",
             "1234567",
             "12a456",
             "123-456",
             "\xD9\xA1\xD9\xA2\xD9\xA3\xD9\xA4\xD9\xA5\xD9\xA6", // Arabic-Indic digits
             "123456\n",
         }) {
        EXPECT_FALSE(Pin::parse(text).has_value()) << text;
    }
}

TEST(PinTest, CopySurvivesTheOriginalBeingWiped) {
    auto original = Pin::parse("314159");
    ASSERT_TRUE(original.has_value());
    const Pin copy = *original;
    original.reset(); // destroys (and wipes) the original
    EXPECT_EQ(copy.digits(), "314159");
}

} // namespace
} // namespace viewport::crypto

#include "common/text.hpp"

#include <gtest/gtest.h>

#include <string>
#include <string_view>

namespace viewport {
namespace {

// Escapes keep the expected bytes independent of the source file's encoding. Literals are split
// where the next character would otherwise be read as another hex digit.
constexpr std::string_view k_utf8_sample = "Gr\xC3\xBC\xC3\x9F"
                                           "e, \xE4\xB8\x96\xE7\x95\x8C \xF0\x9F\x98\x80";
constexpr std::wstring_view k_wide_sample = L"Gr\x00FC\x00DF"
                                            L"e, \x4E16\x754C \xD83D\xDE00";

TEST(TextTest, EmptyStringsConvertToEmpty) {
    const auto utf8 = to_utf8(L"");
    const auto wide = to_wide("");
    ASSERT_TRUE(utf8.has_value());
    ASSERT_TRUE(wide.has_value());
    EXPECT_TRUE(utf8->empty());
    EXPECT_TRUE(wide->empty());
}

TEST(TextTest, ConvertsAscii) {
    const auto utf8 = to_utf8(L"Viewport 1.0");
    ASSERT_TRUE(utf8.has_value()) << utf8.error().describe();
    EXPECT_EQ(*utf8, "Viewport 1.0");
}

TEST(TextTest, ConvertsNonAsciiBothWays) {
    const auto wide = to_wide(k_utf8_sample);
    ASSERT_TRUE(wide.has_value()) << wide.error().describe();
    EXPECT_EQ(*wide, k_wide_sample);

    const auto utf8 = to_utf8(k_wide_sample);
    ASSERT_TRUE(utf8.has_value()) << utf8.error().describe();
    EXPECT_EQ(*utf8, k_utf8_sample);
}

TEST(TextTest, PreservesEmbeddedNul) {
    const std::wstring wide{L"a\0b", 3};
    const auto utf8 = to_utf8(wide);
    ASSERT_TRUE(utf8.has_value());
    EXPECT_EQ(*utf8, std::string("a\0b", 3));
}

TEST(TextTest, RejectsInvalidUtf8) {
    for (const std::string_view invalid : {
             std::string_view{"\xC3\x28"},
             std::string_view{"\xC0\xAF"},
             std::string_view{"\x80"},
             std::string_view{"abc\xFF"},
         }) {
        const auto result = to_wide(invalid);
        ASSERT_FALSE(result.has_value());
        EXPECT_EQ(result.error().kind(), ErrorKind::InvalidArgument);
    }
}

TEST(TextTest, ReplacesUnpairedSurrogateWithReplacementCharacter) {
    const std::wstring wide{L'a', static_cast<wchar_t>(0xD800), L'b'};
    const auto utf8 = to_utf8(wide);
    ASSERT_TRUE(utf8.has_value());
    EXPECT_EQ(
        *utf8,
        "a\xEF\xBF\xBD"
        "b"
    );
}

} // namespace
} // namespace viewport

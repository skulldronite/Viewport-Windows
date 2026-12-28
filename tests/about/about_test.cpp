// The About window's text helpers and built-in license texts.

#include <gtest/gtest.h>

#include <string>

#include "about/capabilities.hpp"
#include "about/license_text.hpp"

namespace viewport::about {
namespace {

TEST(AboutTest, NamesTheCodecsThisPcHandles) {
    EXPECT_EQ(describe({.h264 = true, .h265 = true}), "H.264 and H.265");
    EXPECT_EQ(describe({.h264 = true, .h265 = false}), "H.264");
    EXPECT_EQ(describe({.h264 = false, .h265 = true}), "H.265");
    EXPECT_EQ(describe({}), "none");
}

TEST(AboutTest, GivesAnEditBoxItsLineEndings) {
    EXPECT_EQ(with_windows_line_endings("a\nb\r\nc"), "a\r\nb\r\nc");
    EXPECT_EQ(with_windows_line_endings(""), "");
}

TEST(AboutTest, CarriesTheThirdPartyLicenses) {
    const std::string text = license_text();
    for (const char* name : {"FFmpeg", "libsodium", "Opus", "WIL", "libvpl", "AMF", "ffnvcodec"}) {
        EXPECT_NE(text.find(name), std::string::npos) << name;
    }
    EXPECT_NE(text.find("GNU LESSER GENERAL PUBLIC LICENSE"), std::string::npos);
}

} // namespace
} // namespace viewport::about

#include "protocol/offered_path.hpp"

#include <gtest/gtest.h>

#include <string>
#include <string_view>

namespace viewport::protocol {
namespace {

TEST(OfferedPathTest, OrdinaryNamesAndFoldersAreAccepted) {
    for (const std::string_view path : {
             "report.txt",
             R"(Photos\2026\beach day.jpg)",
             ".gitignore",
             "a..b",
             "console.log",
             "COM10.txt",
             "nul_data",
             "\xC3\xA6\xC3\xB8\xC3\xA5.txt",
         }) {
        EXPECT_TRUE(is_safe_offered_path(path)) << path;
    }
}

TEST(OfferedPathTest, PathsThatLeaveTheTargetFolderAreRefused) {
    for (const std::string_view path : {
             "",
             "..",
             ".",
             R"(..\up.txt)",
             R"(a\..\..\up.txt)",
             R"(a\.\b)",
             R"(\root.txt)",
             R"(\\server\share\x)",
             R"(C:\x)",
             "C:x",
             "a/b",
             R"(a\\b)",
             R"(folder\)",
         }) {
        EXPECT_FALSE(is_safe_offered_path(path)) << path;
    }
}

TEST(OfferedPathTest, StreamsDevicesAndOddNamesAreRefused) {
    for (const std::string_view path : {
             "file.txt:hidden",
             "CON",
             "nul",
             "nul.txt",
             "Aux .log",
             R"(a\COM1)",
             "lpt9.doc",
             "CONIN$",
             "COM\xC2\xB9",
             "trailing.",
             "trailing ",
             "what?",
             "star*",
             "pipe|",
             "quote\"",
             "less<",
             "line\nbreak",
         }) {
        EXPECT_FALSE(is_safe_offered_path(path)) << path;
    }
    EXPECT_FALSE(is_safe_offered_path(std::string_view{"nul\0byte", 8}));
    EXPECT_FALSE(is_safe_offered_path("\xFF\xFE"));
}

TEST(OfferedPathTest, OverlongPathsAreRefused) {
    EXPECT_TRUE(is_safe_offered_path(std::string(k_max_offered_path_units, 'a')));
    EXPECT_FALSE(is_safe_offered_path(std::string(k_max_offered_path_units + 1, 'a')));
}

} // namespace
} // namespace viewport::protocol

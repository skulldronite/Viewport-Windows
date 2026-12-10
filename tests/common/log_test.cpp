#include "common/log.hpp"

#include <windows.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>

namespace viewport {
namespace {

/// A fresh directory per test, removed afterwards.
class LogDirectory : public ::testing::Test {
protected:
    void SetUp() override {
        const auto* const test = ::testing::UnitTest::GetInstance()->current_test_info();
        m_directory = std::filesystem::temp_directory_path()
                      / std::format("viewport-log-test-{}-{}", GetCurrentProcessId(), test->name());
        std::error_code ignored;
        std::filesystem::remove_all(m_directory, ignored);
    }

    void TearDown() override {
        std::error_code ignored;
        std::filesystem::remove_all(m_directory, ignored);
    }

    std::filesystem::path m_directory;
};

/// Tests of the log file itself: only debug builds have one.
class LogTest : public ::testing::Test {
protected:
    void SetUp() override {
        if constexpr (log::k_enabled) {
            const auto* const test = ::testing::UnitTest::GetInstance()->current_test_info();
            m_directory =
                std::filesystem::temp_directory_path()
                / std::format("viewport-log-test-{}-{}", GetCurrentProcessId(), test->name());
            std::error_code ignored;
            std::filesystem::remove_all(m_directory, ignored);
            log::set_minimum_level(log::Level::Debug);
        } else {
            GTEST_SKIP() << "release builds write no log";
        }
    }

    void TearDown() override {
        log::stop_file_logging();
        log::set_minimum_level(log::Level::Debug);
        std::error_code ignored;
        std::filesystem::remove_all(m_directory, ignored);
    }

    [[nodiscard]] std::filesystem::path log_path() const { return m_directory / L"unit.log"; }

    [[nodiscard]] std::string read_log() const {
        const std::ifstream file{log_path(), std::ios::binary};
        std::ostringstream contents;
        contents << file.rdbuf();
        return contents.str();
    }

    void start() const {
        const auto status = log::start_file_logging(m_directory, L"unit");
        ASSERT_TRUE(status.has_value()) << status.error().describe();
    }

    std::filesystem::path m_directory;
};

TEST_F(LogTest, WritesFormattedMessagesToFile) {
    start();
    log::info("hello {}", 42);
    log::stop_file_logging();

    const std::string contents = read_log();
    EXPECT_NE(contents.find("[INFO ] "), std::string::npos) << contents;
    EXPECT_NE(contents.find("hello 42\n"), std::string::npos) << contents;
}

TEST_F(LogTest, AppendsAcrossRestarts) {
    start();
    log::info("first");
    log::stop_file_logging();
    start();
    log::info("second");
    log::stop_file_logging();

    const std::string contents = read_log();
    EXPECT_LT(contents.find("first"), contents.find("second"));
}

TEST_F(LogTest, DropsMessagesBelowMinimumLevel) {
    start();
    log::set_minimum_level(log::Level::Warning);
    EXPECT_FALSE(log::is_enabled(log::Level::Info));
    EXPECT_TRUE(log::is_enabled(log::Level::Error));
    log::info("quiet");
    log::error("loud");
    log::stop_file_logging();

    const std::string contents = read_log();
    EXPECT_EQ(contents.find("quiet"), std::string::npos);
    EXPECT_NE(contents.find("loud"), std::string::npos);
}

TEST_F(LogTest, ReplacesControlCharactersSoLinesCannotBeForged) {
    start();
    log::warning("evil\r\nINJECTED {}", 1);
    log::stop_file_logging();

    const std::string contents = read_log();
    EXPECT_EQ(std::ranges::count(contents, '\n'), 1);
    EXPECT_NE(contents.find("evil  INJECTED 1"), std::string::npos) << contents;
}

using LogFileTest = LogDirectory;

TEST_F(LogFileTest, ReleaseBuildsCreateNoLogAtAll) {
    if constexpr (log::k_enabled) {
        GTEST_SKIP() << "debug builds log";
    } else {
        ASSERT_TRUE(log::start_file_logging(m_directory, L"unit").has_value());
        log::error("anything {}", 1);
        log::stop_file_logging();
        EXPECT_FALSE(std::filesystem::exists(m_directory)); // not even the directory
    }
}

TEST_F(LogFileTest, RejectsFileStemsWithPathCharacters) {
    for (const std::wstring_view stem : {L"", L"..\\escape", L"a/b", L"c:d"}) {
        const auto status = log::start_file_logging(m_directory, stem);
        ASSERT_FALSE(status.has_value());
        EXPECT_EQ(status.error().kind(), ErrorKind::InvalidArgument);
    }
}

TEST_F(LogTest, RotatesAnOversizedLog) {
    std::filesystem::create_directories(m_directory);
    {
        std::ofstream oversized{log_path(), std::ios::binary};
        const std::string chunk(1024, 'x');
        for (std::uintmax_t written = 0; written <= log::k_rotation_size; written += chunk.size()) {
            oversized << chunk;
        }
    }

    start();
    log::info("fresh");
    log::stop_file_logging();

    EXPECT_GT(std::filesystem::file_size(m_directory / L"unit.old.log"), log::k_rotation_size);
    EXPECT_LT(std::filesystem::file_size(log_path()), 1024U);
}

TEST(LogDirectoryTest, DefaultDirectoryIsUnderViewportLogs) {
    const auto directory = log::default_log_directory();
    ASSERT_TRUE(directory.has_value()) << directory.error().describe();
    EXPECT_EQ(directory->filename(), L"logs");
    EXPECT_EQ(directory->parent_path().filename(), L"Viewport");
}

TEST(LogLevelTest, LevelNamesHaveEqualWidth) {
    for (const auto level :
         {log::Level::Debug, log::Level::Info, log::Level::Warning, log::Level::Error}) {
        EXPECT_EQ(log::to_string(level).size(), 5U);
    }
}

} // namespace
} // namespace viewport

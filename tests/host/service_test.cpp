// The parts of the temporary service that need no administrator rights. Installing and running
// it is checked by hand: a test must not change the PC.

#include "host/service/staging.hpp"

#include <windows.h>

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>

#include "host/ipc/identity.hpp"
#include "host/service/agent_process.hpp"
#include "host/service/service_control.hpp"
#include "host/service/service_main.hpp"

namespace viewport::host::service {
namespace {

/// A folder of this test's own, with a file to stage.
class StagingTest : public testing::Test {
protected:
    void SetUp() override {
        const auto suffix = ipc::random_hex(8);
        ASSERT_TRUE(suffix.has_value());
        m_root = std::filesystem::temp_directory_path() / (L"viewport-test-" + *suffix);
        std::filesystem::create_directories(m_root);
        m_source = m_root / L"Host.exe";
        std::ofstream{m_source} << "not really an exe";
    }
    void TearDown() override {
        std::error_code error;
        std::filesystem::remove_all(m_root, error);
    }

    std::filesystem::path m_root;
    std::filesystem::path m_source;
};

TEST_F(StagingTest, CopiesIntoANewFolderEveryTime) {
    const auto first = stage_executable(m_source, m_root, StagingAccess::CurrentUser);
    const auto second = stage_executable(m_source, m_root, StagingAccess::CurrentUser);
    ASSERT_TRUE(first.has_value()) << first.error().describe();
    ASSERT_TRUE(second.has_value()) << second.error().describe();
    EXPECT_NE(first->parent_path(), second->parent_path());
    EXPECT_EQ(first->filename(), L"Host.exe");
    EXPECT_EQ(std::filesystem::file_size(*first), std::filesystem::file_size(m_source));
}

TEST_F(StagingTest, RemovesOnlyStagingFolders) {
    const auto staged = stage_executable(m_source, m_root, StagingAccess::CurrentUser);
    ASSERT_TRUE(staged.has_value()) << staged.error().describe();
    const std::filesystem::path other = m_root / L"Viewport-notes";
    std::filesystem::create_directory(other);

    EXPECT_EQ(remove_stale_stages(m_root, StagingAccess::CurrentUser), 1U);
    EXPECT_FALSE(std::filesystem::exists(staged->parent_path()));
    EXPECT_TRUE(std::filesystem::exists(other));
    EXPECT_TRUE(std::filesystem::exists(m_source));
}

TEST_F(StagingTest, LeavesAStagingFolderThatHasFoldersInside) {
    const auto staged = stage_executable(m_source, m_root, StagingAccess::CurrentUser);
    ASSERT_TRUE(staged.has_value());
    const std::filesystem::path inner = staged->parent_path() / L"inner";
    std::filesystem::create_directory(inner);

    EXPECT_EQ(remove_stale_stages(m_root, StagingAccess::CurrentUser), 0U);
    EXPECT_TRUE(std::filesystem::exists(inner)); // nothing deeper is ever deleted
}

TEST(ServiceTest, RemovingAServiceThatDoesNotExistSucceeds) {
    const auto removed = remove_service(L"ViewportNoSuchServiceForTests");
    EXPECT_TRUE(removed.has_value()) << removed.error().describe();
}

TEST(ServiceTest, ReadsOnlyWellFormedArguments) {
    const std::array<const wchar_t*, 2> good{L"4321", L"Viewport.Agent.1"};
    const auto parsed = parse_service_arguments(good);
    ASSERT_TRUE(parsed.has_value());
    EXPECT_EQ(parsed->window_process, 4321U);
    EXPECT_EQ(parsed->pipe_name, L"Viewport.Agent.1");

    const std::array<const wchar_t*, 2> no_process{L"x", L"name"};
    const std::array<const wchar_t*, 2> no_name{L"4", L""};
    EXPECT_FALSE(parse_service_arguments(no_process).has_value());
    EXPECT_FALSE(parse_service_arguments(no_name).has_value());
    EXPECT_FALSE(parse_service_arguments({}).has_value());
}

TEST(ServiceTest, AnAgentThatKeepsDyingIsRestartedLessAndLessOften) {
    const std::uint64_t first = restart_delay(0, 0);
    EXPECT_GT(first, 0U);
    EXPECT_EQ(restart_delay(first, 0), first * 2);
    std::uint64_t delay = first;
    for (int failures = 0; failures < 20; ++failures) {
        delay = restart_delay(delay, 1'000);
    }
    EXPECT_EQ(delay, 30'000U);
    EXPECT_EQ(restart_delay(delay, 60'000), first); // it had been working
}

} // namespace
} // namespace viewport::host::service

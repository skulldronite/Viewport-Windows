// The parts of the temporary service that need no administrator rights. Installing and running
// it is checked by hand: a test must not change the PC.

#include "host/service/staging.hpp"

#include <windows.h>

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <system_error>

#include "host/ipc/identity.hpp"
#include "host/service/agent_process.hpp"
#include "host/service/sas_policy.hpp"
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

/// Policy keys of this test's own, under this user's part of the registry.
class SasPolicyTest : public testing::Test {
protected:
    void SetUp() override {
        const auto suffix = ipc::random_hex(8);
        ASSERT_TRUE(suffix.has_value());
        m_base = LR"(Software\ViewportTests\)" + *suffix;
        m_keys = {
            .root = HKEY_CURRENT_USER,
            .policy = m_base + LR"(\policy)",
            .backup = m_base + LR"(\backup)",
        };
    }
    void TearDown() override { RegDeleteTreeW(HKEY_CURRENT_USER, m_base.c_str()); }

    [[nodiscard]] std::optional<DWORD> policy() const {
        DWORD value = 0;
        DWORD size = sizeof(value);
        if (RegGetValueW(
                m_keys.root,
                m_keys.policy.c_str(),
                L"SoftwareSASGeneration",
                RRF_RT_REG_DWORD,
                nullptr,
                &value,
                &size
            )
            != ERROR_SUCCESS) {
            return std::nullopt;
        }
        return value;
    }

    void set_policy(DWORD value) const {
        ASSERT_EQ(
            RegSetKeyValueW(
                m_keys.root,
                m_keys.policy.c_str(),
                L"SoftwareSASGeneration",
                REG_DWORD,
                &value,
                sizeof(value)
            ),
            ERROR_SUCCESS
        );
    }

    std::wstring m_base;
    SasPolicyKeys m_keys;
};

TEST_F(SasPolicyTest, AValueThatWasNotThereIsRemovedAgain) {
    ASSERT_TRUE(allow_software_sas(m_keys).has_value());
    EXPECT_EQ(policy(), 1U);
    ASSERT_TRUE(restore_software_sas(m_keys).has_value());
    EXPECT_EQ(policy(), std::nullopt);
}

TEST_F(SasPolicyTest, TheOriginalValueSurvivesARunThatCrashed) {
    set_policy(2);
    ASSERT_TRUE(allow_software_sas(m_keys).has_value());
    ASSERT_TRUE(allow_software_sas(m_keys).has_value()); // the next run, no restore between
    EXPECT_EQ(policy(), 3U);
    ASSERT_TRUE(restore_software_sas(m_keys).has_value());
    EXPECT_EQ(policy(), 2U);
}

TEST_F(SasPolicyTest, RestoringLeavesNoEmptyKeyBehind) {
    ASSERT_TRUE(allow_software_sas(m_keys).has_value());
    ASSERT_TRUE(restore_software_sas(m_keys).has_value());
    HKEY key = nullptr;
    EXPECT_EQ(
        RegOpenKeyExW(m_keys.root, m_keys.backup.c_str(), 0, KEY_READ, &key), ERROR_FILE_NOT_FOUND
    );
}

TEST_F(SasPolicyTest, RestoringWithNothingChangedLeavesThePolicyAlone) {
    set_policy(3);
    ASSERT_TRUE(restore_software_sas(m_keys).has_value());
    EXPECT_EQ(policy(), 3U);
}

} // namespace
} // namespace viewport::host::service

#include "clipboard/file_receiver.hpp"

#include <gtest/gtest.h>

#include <windows.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <vector>

#include "protocol/bulk_messages.hpp"

namespace viewport::clipboard {
namespace {

class FileReceiverTest : public ::testing::Test {
protected:
    void SetUp() override {
        const auto* const test = ::testing::UnitTest::GetInstance()->current_test_info();
        m_folder = std::filesystem::temp_directory_path()
                   / std::format("viewport-save-{}-{}", GetCurrentProcessId(), test->name());
        std::filesystem::create_directories(m_folder);
    }
    void TearDown() override {
        std::error_code ignored;
        std::filesystem::remove_all(m_folder, ignored);
    }

    /// Offers `content` as the next file.
    void add_file(const std::string& path, const std::string& content) {
        m_files.push_back({.path = path, .size = content.size(), .modified = k_modified});
        m_contents.push_back(content);
    }
    void add_folder(const std::string& path) {
        m_files.push_back({.path = path, .directory = true});
        m_contents.emplace_back();
    }

    [[nodiscard]] FetchPiece source() const {
        return [this](std::uint32_t index, std::uint64_t offset, std::uint32_t length) {
            const std::string& content = m_contents.at(index);
            const auto piece = content.substr(static_cast<std::size_t>(offset), length);
            protocol::ClipboardData data{
                .status = protocol::FetchStatus::Ok,
                .total = content.size(),
            };
            for (const char letter : piece) {
                data.bytes.push_back(static_cast<std::byte>(letter));
            }
            return std::optional{data};
        };
    }

    [[nodiscard]] SaveResult save() const {
        return save_files(m_files, m_folder, source(), [](auto, auto, auto) {
            return SaveStep::Continue;
        });
    }

    [[nodiscard]] std::string read(const std::filesystem::path& relative) const {
        std::ifstream file{m_folder / relative, std::ios::binary};
        return {std::istreambuf_iterator<char>{file}, {}};
    }

    [[nodiscard]] bool empty() const { return std::filesystem::is_empty(m_folder); }

    static constexpr std::uint64_t k_modified = 133'500'000'000'000'000ULL;
    std::filesystem::path m_folder;
    std::vector<protocol::OfferedFile> m_files;
    std::vector<std::string> m_contents;
};

TEST_F(FileReceiverTest, KeepsTheStructureContentAndTimes) {
    add_folder("top");
    add_folder(R"(top\empty)");
    add_file(R"(top\a.txt)", "alpha");
    add_file("big.bin", std::string(std::size_t{protocol::k_max_bulk_read} * 2 + 5, 'b'));
    add_file("none.txt", "");

    ASSERT_EQ(save(), SaveResult::Saved);

    EXPECT_EQ(read(R"(top\a.txt)"), "alpha");
    EXPECT_TRUE(std::filesystem::is_directory(m_folder / "top" / "empty"));
    EXPECT_EQ(read("big.bin"), m_contents.at(3));
    EXPECT_TRUE(std::filesystem::exists(m_folder / "none.txt"));
    WIN32_FILE_ATTRIBUTE_DATA found{};
    ASSERT_NE(
        GetFileAttributesExW((m_folder / "big.bin").c_str(), GetFileExInfoStandard, &found), FALSE
    );
    EXPECT_EQ(
        (std::uint64_t{found.ftLastWriteTime.dwHighDateTime} << 32U)
            | found.ftLastWriteTime.dwLowDateTime,
        k_modified
    );
}

TEST_F(FileReceiverTest, NeverOverwritesWhatIsThere) {
    std::ofstream{m_folder / "a.txt"} << "mine";
    std::filesystem::create_directories(m_folder / "top");
    std::ofstream{m_folder / "top" / "keep.txt"} << "kept";
    add_file("a.txt", "theirs");
    add_folder("top");
    add_file(R"(top\keep.txt)", "new");

    ASSERT_EQ(save(), SaveResult::Saved);
    ASSERT_EQ(save(), SaveResult::Saved);

    EXPECT_EQ(read("a.txt"), "mine");
    EXPECT_EQ(read("a (2).txt"), "theirs");
    EXPECT_EQ(read("a (3).txt"), "theirs");
    EXPECT_EQ(read(R"(top\keep.txt)"), "kept");
    EXPECT_EQ(read(R"(top (2)\keep.txt)"), "new");
    EXPECT_EQ(read(R"(top (3)\keep.txt)"), "new");
}

TEST_F(FileReceiverTest, TwoItemsWithOneNameBothArrive) {
    add_folder("same");
    add_file(R"(same\one.txt)", "1");
    add_folder("same");
    add_file(R"(same\two.txt)", "2");

    ASSERT_EQ(save(), SaveResult::Saved);

    EXPECT_EQ(read(R"(same\one.txt)"), "1");
    EXPECT_EQ(read(R"(same (2)\two.txt)"), "2");
}

TEST_F(FileReceiverTest, AFailedTransferLeavesNothing) {
    add_folder("top");
    add_file(R"(top\a.txt)", "alpha");
    add_file("b.txt", "beta");
    const FetchPiece good = source();

    const auto result = save_files(
        m_files,
        m_folder,
        [&good](std::uint32_t index, std::uint64_t offset, std::uint32_t length) {
            return index == 2 ? std::nullopt : good(index, offset, length);
        },
        [](auto, auto, auto) { return SaveStep::Continue; }
    );

    EXPECT_EQ(result, SaveResult::Failed);
    EXPECT_TRUE(empty());
}

TEST_F(FileReceiverTest, CancelKeepsWhatIsCompleteAndRemovesThePartialFile) {
    std::ofstream{m_folder / "mine.txt"} << "mine";
    add_folder("top");
    add_folder(R"(top\empty)");
    add_folder(R"(top\later)");
    add_file(R"(top\done.txt)", "done");
    add_file(R"(top\later\part.bin)", std::string(std::size_t{protocol::k_max_bulk_read} * 3, 'a'));
    add_file(R"(top\later\never.txt)", "never");
    add_folder("other");
    add_file(R"(other\never.txt)", "never");
    int calls = 0;

    const auto result = save_files(m_files, m_folder, source(), [&calls](auto, auto, auto) {
        return ++calls < 3 ? SaveStep::Continue : SaveStep::Cancel;
    });

    EXPECT_EQ(result, SaveResult::Cancelled);
    EXPECT_EQ(read(R"(top\done.txt)"), "done");
    EXPECT_TRUE(std::filesystem::is_directory(m_folder / "top" / "empty"));
    EXPECT_FALSE(std::filesystem::exists(m_folder / "top" / "later"));
    EXPECT_FALSE(std::filesystem::exists(m_folder / "other"));
    EXPECT_EQ(read("mine.txt"), "mine");
}

TEST_F(FileReceiverTest, CancelInTheOnlyFileLeavesNothingOfIt) {
    add_folder("top");
    add_file(R"(top\a.bin)", std::string(std::size_t{protocol::k_max_bulk_read} * 2, 'a'));

    const auto result =
        save_files(m_files, m_folder, source(), [](auto, auto, auto) { return SaveStep::Cancel; });

    EXPECT_EQ(result, SaveResult::Cancelled);
    EXPECT_TRUE(empty());
}

TEST_F(FileReceiverTest, ACancelFromTheSenderKeepsWhatIsComplete) {
    add_file("done.txt", "done");
    add_file("part.txt", "part");
    const FetchPiece good = source();

    const auto result = save_files(
        m_files,
        m_folder,
        [&good](std::uint32_t index, std::uint64_t offset, std::uint32_t length) {
            auto piece = good(index, offset, length);
            if (index == 1) {
                piece->status = protocol::FetchStatus::Cancelled;
            }
            return piece;
        },
        [](auto, auto, auto) { return SaveStep::Continue; }
    );

    EXPECT_EQ(result, SaveResult::Cancelled);
    EXPECT_EQ(read("done.txt"), "done");
    EXPECT_FALSE(std::filesystem::exists(m_folder / "part.txt"));
}

TEST_F(FileReceiverTest, AnAbandonedTransferLeavesNothing) {
    add_file("done.txt", "done");
    add_file("part.txt", "part");
    int calls = 0;

    const auto result = save_files(m_files, m_folder, source(), [&calls](auto, auto, auto) {
        return ++calls < 2 ? SaveStep::Continue : SaveStep::Abandon;
    });

    EXPECT_EQ(result, SaveResult::Failed);
    EXPECT_TRUE(empty());
}

TEST_F(FileReceiverTest, RefusesWhatWouldLandElsewhere) {
    std::filesystem::create_directories(m_folder / "there");
    for (const auto* const path : {R"(..\out.txt)", R"(there\in.txt)", R"(C:\out.txt)"}) {
        m_files.clear();
        m_contents.clear();
        add_file(path, "x"); // "there" was not part of the transfer

        EXPECT_EQ(save(), SaveResult::Failed) << path;
    }
    EXPECT_FALSE(std::filesystem::exists(m_folder / "there" / "in.txt"));
}

} // namespace
} // namespace viewport::clipboard

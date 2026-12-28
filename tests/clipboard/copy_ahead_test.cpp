#include "clipboard/copy_ahead.hpp"

#include <gtest/gtest.h>

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <semaphore>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

#include "protocol/bulk_messages.hpp"

namespace viewport::clipboard {
namespace {

using namespace std::chrono_literals;

constexpr std::uint64_t k_two_pieces = std::uint64_t{protocol::k_max_bulk_read} + 100;

class CopyAheadTest : public ::testing::Test {
protected:
    void TearDown() override {
        std::error_code ignored;
        std::filesystem::remove_all(m_root, ignored);
    }

    /// Every byte of file `index` is its number.
    [[nodiscard]] static protocol::ClipboardData
    piece(const protocol::ClipboardFetch& fetch, std::uint64_t size) {
        const auto count =
            static_cast<std::size_t>(std::min<std::uint64_t>(fetch.length, size - fetch.offset));
        return {
            .request = 0,
            .status = protocol::FetchStatus::Ok,
            .total = size,
            .bytes = std::vector<std::byte>(count, static_cast<std::byte>(fetch.index)),
        };
    }

    [[nodiscard]] static protocol::ClipboardOffer two_files() {
        return {
            .id = 7,
            .files = {
                {.path = "d", .directory = true},
                {.path = "d\\big", .size = k_two_pieces},
                {.path = "small", .size = 3},
            },
        };
    }

    [[nodiscard]] static std::uint64_t size_of(std::uint32_t index) {
        return two_files().files.at(index).size;
    }

    [[nodiscard]] static bool gone(const std::filesystem::path& path) {
        for (int wait = 0; wait < 100 && std::filesystem::exists(path); ++wait) {
            std::this_thread::sleep_for(20ms);
        }
        return !std::filesystem::exists(path);
    }

    std::filesystem::path m_root = std::filesystem::temp_directory_path()
                                   / (L"viewport-ahead-" + std::to_wstring(GetCurrentProcessId()));
};

TEST_F(CopyAheadTest, FetchesAtOnceAndServesFromItsFolder) {
    std::atomic<int> fetched = 0;
    auto ahead = CopyAhead::start(
        m_root,
        two_files(),
        {
            .fetch = [&fetched](const auto& fetch) {
                ++fetched;
                return std::optional{piece(fetch, size_of(fetch.index))};
            },
        }
    );
    ASSERT_NE(ahead, nullptr);

    const auto small = ahead->read(2, 0, 100);
    ASSERT_TRUE(small.has_value());
    EXPECT_EQ(small->total, 3U);
    EXPECT_EQ(small->bytes, std::vector<std::byte>(3, std::byte{2}));
    const auto tail = ahead->read(1, protocol::k_max_bulk_read, 1000);
    ASSERT_TRUE(tail.has_value());
    EXPECT_EQ(tail->bytes.size(), 100U);
    EXPECT_EQ(fetched, 3); // reading fetched nothing again

    const auto folder = ahead->folder();
    EXPECT_EQ(std::filesystem::file_size(folder / "1"), k_two_pieces);
    ahead.reset();
    EXPECT_FALSE(std::filesystem::exists(folder));
}

TEST_F(CopyAheadTest, WhatWasPastedGivesItsSpaceBackAndIsFetchedAgain) {
    std::atomic<int> fetched = 0;
    const auto ahead = CopyAhead::start(
        m_root,
        two_files(),
        {
            .fetch = [&fetched](const auto& fetch) {
                ++fetched;
                return std::optional{piece(fetch, size_of(fetch.index))};
            },
        }
    );
    ASSERT_NE(ahead, nullptr);
    ASSERT_TRUE(ahead->read(2, 0, 3).has_value()); // the last file: everything has arrived
    EXPECT_TRUE(gone(ahead->folder() / "2"));      // read to its end

    const auto big = ahead->folder() / "1";
    const auto on_disk = [&big] {
        return GetCompressedFileSizeW(big.c_str(), nullptr);
    };
    const DWORD before = on_disk();
    ASSERT_TRUE(ahead->read(1, 0, protocol::k_max_bulk_read).has_value());
    EXPECT_GE(before, protocol::k_max_bulk_read);
    EXPECT_LE(on_disk(), 64U * 1024U); // the unit with the 100 bytes not yet read
    EXPECT_EQ(fetched, 3);

    const auto again = ahead->read(1, 10, 100);
    ASSERT_TRUE(again.has_value());
    EXPECT_EQ(again->bytes, std::vector<std::byte>(100, std::byte{1}));
    EXPECT_EQ(fetched, 4);

    ASSERT_TRUE(ahead->read(1, protocol::k_max_bulk_read, 1000).has_value());
    EXPECT_TRUE(gone(big));
}

TEST_F(CopyAheadTest, AReaderThatIsQuickerWaitsForTheRest) {
    std::binary_semaphore release{0};
    const auto ahead = CopyAhead::start(
        m_root,
        two_files(),
        {
            .fetch = [&](const auto& fetch) {
                if (fetch.offset != 0) {
                    release.acquire();
                }
                return std::optional{piece(fetch, size_of(fetch.index))};
            },
        }
    );
    ASSERT_NE(ahead, nullptr);
    std::atomic<bool> read = false;
    std::optional<protocol::ClipboardData> rest;
    std::thread paste{[&] {
        rest = ahead->read(1, protocol::k_max_bulk_read, 1000);
        read = true;
    }};
    std::this_thread::sleep_for(100ms);
    EXPECT_FALSE(read);
    release.release();
    paste.join();
    ASSERT_TRUE(rest.has_value());
    EXPECT_EQ(rest->bytes.size(), 100U);
}

TEST_F(CopyAheadTest, CancellingRemovesThePartialFileAndKeepsWhatIsComplete) {
    std::binary_semaphore asked{0};
    std::binary_semaphore release{0};
    const auto ahead = CopyAhead::start(
        m_root,
        two_files(),
        {
            .fetch = [&](const auto& fetch) {
                if (fetch.offset != 0) {
                    asked.release();
                    release.acquire();
                }
                return std::optional{piece(fetch, size_of(fetch.index))};
            },
        }
    );
    ASSERT_NE(ahead, nullptr);
    asked.acquire();
    ahead->cancel();
    EXPECT_FALSE(ahead->read(2, 0, 3).has_value()); // never started
    release.release();
    EXPECT_TRUE(gone(ahead->folder() / "2"));
    const auto first = ahead->read(1, 0, 10);
    ASSERT_TRUE(first.has_value()); // what had arrived can still be read
}

TEST_F(CopyAheadTest, AfterAFailureThePasteFetchesItself) {
    std::atomic<bool> broken = true;
    const auto ahead = CopyAhead::start(
        m_root,
        two_files(),
        {
            .fetch = [&](const auto& fetch) {
                return broken.exchange(false) ? std::nullopt
                                              : std::optional{piece(fetch, size_of(fetch.index))};
            },
        }
    );
    ASSERT_NE(ahead, nullptr);
    const auto small = ahead->read(2, 0, 100);
    ASSERT_TRUE(small.has_value());
    EXPECT_EQ(small->bytes.size(), 3U);
}

TEST_F(CopyAheadTest, NothingIsFetchedIfTheDiskLacksRoom) {
    protocol::ClipboardOffer offer{.id = 1, .files = {{.path = "huge", .size = 1ULL << 60U}}};
    EXPECT_EQ(CopyAhead::start(m_root, std::move(offer), {}), nullptr);
}

TEST_F(CopyAheadTest, NothingIsTouchedIfTheUserCannotBeActedAs) {
    EXPECT_EQ(CopyAhead::start(m_root, two_files(), {.as_user = [] { return nullptr; }}), nullptr);
    EXPECT_FALSE(std::filesystem::exists(m_root));
}

TEST_F(CopyAheadTest, LeftoversAreRemovedButNotFoldersInUse) {
    const auto ahead = CopyAhead::start(
        m_root,
        two_files(),
        {
            .fetch = [](const auto& fetch) {
                return std::optional{piece(fetch, size_of(fetch.index))};
            },
        }
    );
    ASSERT_NE(ahead, nullptr);
    std::filesystem::create_directories(m_root / "crashed" / "inside");

    CopyAhead::remove_stale(m_root);

    EXPECT_FALSE(std::filesystem::exists(m_root / "crashed"));
    EXPECT_TRUE(std::filesystem::exists(ahead->folder()));
}

} // namespace
} // namespace viewport::clipboard

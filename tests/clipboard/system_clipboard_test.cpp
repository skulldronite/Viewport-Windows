// These tests use a real Windows clipboard: one of their own, in a window station of their own,
// so that what the user has copied is never touched.

#include "clipboard/system_clipboard.hpp"

#include <gtest/gtest.h>

#include <windows.h>

#include <wil/resource.h>

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstring>
#include <mutex>
#include <optional>
#include <span>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "clipboard/clipboard_item.hpp"
#include "clipboard/clipboard_sync.hpp"
#include "clipboard/clipboard_transfer.hpp"
#include "protocol/control_messages.hpp"

namespace viewport::clipboard {
namespace {

using namespace std::chrono_literals;

[[nodiscard]] ClipboardItem text_item(std::string_view text) {
    const auto bytes = std::as_bytes(std::span{text});
    return ClipboardItem{.bytes = {bytes.begin(), bytes.end()}};
}

/// Stands in for another program: owns a window it copies from.
class SystemClipboardTest : public ::testing::Test {
protected:
    /// Moves the whole test program to a window station of its own.
    static void SetUpTestSuite() {
        static bool moved = false;
        if (moved) {
            return;
        }
        auto* station = CreateWindowStationW(nullptr, 0, WINSTA_ALL_ACCESS, nullptr);
        ASSERT_NE(station, nullptr) << GetLastError();
        ASSERT_NE(SetProcessWindowStation(station), FALSE) << GetLastError();
        auto* desktop = CreateDesktopW(L"Default", nullptr, nullptr, 0, GENERIC_ALL, nullptr);
        ASSERT_NE(desktop, nullptr) << GetLastError();
        ASSERT_NE(SetThreadDesktop(desktop), FALSE) << GetLastError();
        moved = true; // both stay open until the process ends
    }

    void SetUp() override {
        m_window.reset(CreateWindowExW(
            0, L"STATIC", nullptr, 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr
        ));
        ASSERT_TRUE(m_window) << GetLastError();
    }

    /// Adds a format to what was copied last, the way password managers mark their content.
    void mark(const wchar_t* format, DWORD value) const {
        ASSERT_NE(OpenClipboard(m_window.get()), FALSE);
        auto* memory = GlobalAlloc(GMEM_MOVEABLE, sizeof(value));
        ASSERT_NE(memory, nullptr);
        std::memcpy(GlobalLock(memory), &value, sizeof(value));
        GlobalUnlock(memory);
        EXPECT_NE(SetClipboardData(RegisterClipboardFormatW(format), memory), nullptr);
        CloseClipboard();
    }

    wil::unique_hwnd m_window;
};

/// What a ClipboardSync sends, put back together.
class Sent {
public:
    [[nodiscard]] SendChunk sender() {
        return [this](const protocol::ClipboardChunk& chunk) {
            const std::scoped_lock lock{m_mutex};
            if (auto complete = m_assembler.add(chunk)) {
                if (auto item = unpack(*complete)) {
                    m_items.push_back(std::move(*item));
                    m_arrived.notify_all();
                }
            }
            return true;
        };
    }

    /// Whether `count` items have been sent within `timeout`.
    [[nodiscard]] bool wait_for(std::size_t count, std::chrono::milliseconds timeout = 3s) {
        std::unique_lock lock{m_mutex};
        return m_arrived.wait_for(lock, timeout, [&] { return m_items.size() >= count; });
    }

    [[nodiscard]] std::vector<ClipboardItem> items() {
        const std::scoped_lock lock{m_mutex};
        return m_items;
    }

private:
    std::mutex m_mutex;
    std::condition_variable m_arrived;
    ClipboardAssembler m_assembler;
    std::vector<ClipboardItem> m_items;
};

TEST_F(SystemClipboardTest, TextWithAnyCharactersComesBack) {
    const auto item = text_item("caf\xC3\xA9 \xF0\x9F\x98\x80\r\nsecond line");
    ASSERT_TRUE(write_clipboard(m_window.get(), item));
    EXPECT_EQ(read_clipboard(m_window.get()), item);
}

TEST_F(SystemClipboardTest, APictureKeepsItsColoursAndWhichWayIsUp) {
    ClipboardItem item{
        .kind = protocol::ClipboardKind::Image,
        .width = 3,
        .height = 2,
        .bytes = {},
    };
    for (unsigned value = 0; value < 3 * 2 * 4; ++value) {
        item.bytes.push_back(static_cast<std::byte>(value * 10));
    }
    ASSERT_TRUE(write_clipboard(m_window.get(), item));
    const auto read = read_clipboard(m_window.get());
    ASSERT_TRUE(read.has_value());
    EXPECT_EQ(read->width, 3);
    EXPECT_EQ(read->height, 2);
    ASSERT_EQ(read->bytes.size(), item.bytes.size());
    for (std::size_t index = 0; index < item.bytes.size(); ++index) {
        if (index % 4 != 3) { // the fourth byte of a pixel carries nothing here
            EXPECT_EQ(read->bytes.at(index), item.bytes.at(index)) << "byte " << index;
        }
    }
}

TEST_F(SystemClipboardTest, ContentMarkedPrivateIsNeverRead) {
    for (const auto* format : {
             L"ExcludeClipboardContentFromMonitorProcessing",
             L"Clipboard Viewer Ignore",
             L"CanIncludeInClipboardHistory",
             L"CanUploadToCloudClipboard",
         }) {
        ASSERT_TRUE(write_clipboard(m_window.get(), text_item("a password")));
        mark(format, 0);
        EXPECT_FALSE(read_clipboard(m_window.get()).has_value()) << format;
    }
    ASSERT_TRUE(write_clipboard(m_window.get(), text_item("not a secret")));
    mark(L"CanIncludeInClipboardHistory", 1); // allowed, said out loud
    EXPECT_TRUE(read_clipboard(m_window.get()).has_value());
}

TEST_F(SystemClipboardTest, WritingRefusesTextThatIsNotUtf8) {
    ASSERT_TRUE(write_clipboard(m_window.get(), text_item("kept")));
    EXPECT_FALSE(write_clipboard(m_window.get(), text_item("\xFF\xFE broken")));
    EXPECT_EQ(read_clipboard(m_window.get()), text_item("kept"));
}

TEST_F(SystemClipboardTest, OnlyWhatIsCopiedWhileSharingIsSent) {
    ASSERT_TRUE(write_clipboard(m_window.get(), text_item("before")));
    Sent sent;
    ClipboardSync sync;
    ASSERT_TRUE(sync.start(sent.sender()));
    EXPECT_FALSE(sent.wait_for(1, 300ms));

    ASSERT_TRUE(write_clipboard(m_window.get(), text_item("during")));
    ASSERT_TRUE(sent.wait_for(1));
    EXPECT_EQ(sent.items().front(), text_item("during"));

    sync.stop();
    ASSERT_TRUE(write_clipboard(m_window.get(), text_item("after")));
    EXPECT_FALSE(sent.wait_for(2, 300ms));
}

TEST_F(SystemClipboardTest, WhatIsReceivedIsWrittenAndNotSentBack) {
    Sent sent;
    ClipboardSync sync;
    ASSERT_TRUE(sync.start(sent.sender()));
    const auto item = text_item("from the other computer");
    const auto packed = pack(item);
    ASSERT_TRUE(packed.has_value());
    sync.receive(make_chunk(*packed, 1, 0));

    std::optional<ClipboardItem> written;
    for (int attempt = 0; attempt < 100 && written != item; ++attempt) {
        std::this_thread::sleep_for(20ms);
        written = read_clipboard(m_window.get());
    }
    EXPECT_EQ(written, item);
    // A clipboard tool putting the same thing back under its own name is not a new copy.
    ASSERT_TRUE(write_clipboard(m_window.get(), item));
    EXPECT_FALSE(sent.wait_for(1, 300ms));
}

TEST_F(SystemClipboardTest, APrivateCopyIsNotSent) {
    Sent sent;
    ClipboardSync sync;
    ASSERT_TRUE(sync.start(sent.sender()));
    // Marked in the same breath as it is copied, which is how programs do it.
    ASSERT_NE(OpenClipboard(m_window.get()), FALSE);
    EmptyClipboard();
    auto* text = GlobalAlloc(GHND, sizeof(L"secret"));
    std::memcpy(GlobalLock(text), L"secret", sizeof(L"secret"));
    GlobalUnlock(text);
    SetClipboardData(CF_UNICODETEXT, text);
    SetClipboardData(
        RegisterClipboardFormatW(L"ExcludeClipboardContentFromMonitorProcessing"),
        GlobalAlloc(GHND, 1)
    );
    CloseClipboard();
    EXPECT_FALSE(sent.wait_for(1, 500ms));
}

} // namespace
} // namespace viewport::clipboard

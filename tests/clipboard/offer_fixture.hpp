// What the "Everything" clipboard tests share: files to copy and ways to copy them.

#pragma once

#include <gtest/gtest.h>

#include <windows.h>

#include <shlobj.h>
#include <wil/resource.h>

#include <cstddef>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "private_station.hpp"

namespace viewport::clipboard {

/// A private clipboard, a window that stands for another program, and a folder of its own.
class OfferTest : public ::testing::Test {
protected:
    void SetUp() override {
        ASSERT_TRUE(use_private_clipboard()) << GetLastError();
        m_window.reset(CreateWindowExW(
            0, L"STATIC", nullptr, 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr
        ));
        ASSERT_TRUE(m_window) << GetLastError();
        // The station may outlive a test program, and its content with it.
        ASSERT_NE(OpenClipboard(m_window.get()), FALSE);
        EmptyClipboard();
        CloseClipboard();
        m_folder = std::filesystem::temp_directory_path()
                   / std::format("viewport-offer-{}", GetCurrentProcessId());
        std::filesystem::create_directories(m_folder);
    }

    void TearDown() override {
        std::error_code ignored;
        std::filesystem::remove_all(m_folder, ignored);
    }

    [[nodiscard]] std::filesystem::path
    write_file(const std::wstring& name, std::string_view content) const {
        const auto path = m_folder / name;
        std::filesystem::create_directories(path.parent_path());
        std::ofstream{path, std::ios::binary} << content;
        return path;
    }

    /// Puts one block on the clipboard, replacing what was there.
    void copy(UINT format, std::span<const std::byte> bytes) const {
        ASSERT_NE(OpenClipboard(m_window.get()), FALSE);
        EmptyClipboard();
        add(format, bytes);
        CloseClipboard();
    }

    void copy_text(std::wstring_view text) const {
        const std::wstring terminated{text};
        copy(CF_UNICODETEXT, std::as_bytes(std::span{terminated.c_str(), terminated.size() + 1}));
    }

    /// The clipboard must be open.
    static void add(UINT format, std::span<const std::byte> bytes) {
        HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes.size());
        ASSERT_NE(memory, nullptr);
        std::memcpy(GlobalLock(memory), bytes.data(), bytes.size());
        GlobalUnlock(memory);
        ASSERT_NE(SetClipboardData(format, memory), nullptr);
    }

    /// Copies files the way Explorer does.
    void copy_files(const std::vector<std::filesystem::path>& paths) const {
        std::wstring names;
        for (const auto& path : paths) {
            names += path.wstring();
            names += L'\0';
        }
        names += L'\0';
        DROPFILES header{};
        header.pFiles = sizeof(header);
        header.fWide = TRUE;
        std::vector<std::byte> block(sizeof(header) + (names.size() * sizeof(wchar_t)));
        std::memcpy(block.data(), &header, sizeof(header));
        std::memcpy(
            std::span{block}.subspan(sizeof(header)).data(),
            names.data(),
            names.size() * sizeof(wchar_t)
        );
        copy(CF_HDROP, block);
    }

    wil::unique_hwnd m_window;
    std::filesystem::path m_folder;
};

} // namespace viewport::clipboard

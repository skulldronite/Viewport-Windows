// What is offered from the clipboard, and what a program pasting it on the other side gets.
// The two sides are connected directly: each request goes straight to the offer.

#include <gtest/gtest.h>

#include <windows.h>

#include <ole2.h>
#include <shlobj.h>
#include <wil/com.h>
#include <wil/resource.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "clipboard/fetcher.hpp"
#include "clipboard/file_list.hpp"
#include "clipboard/local_offer.hpp"
#include "clipboard/remote_data.hpp"
#include "clipboard/win32_clipboard.hpp"
#include "offer_fixture.hpp"
#include "protocol/bulk_messages.hpp"

namespace viewport::clipboard {
namespace {

using protocol::ClipboardFormat;

[[nodiscard]] std::shared_ptr<Fetcher> fetch_from(LocalOffer& offer) {
    const auto link = std::make_shared<std::weak_ptr<Fetcher>>();
    auto fetcher = std::make_shared<Fetcher>([&offer, link](const protocol::ClipboardFetch& fetch) {
        if (const auto back = link->lock()) {
            back->deliver(offer.answer(fetch));
        }
        return true;
    });
    *link = fetcher;
    return fetcher;
}

[[nodiscard]] FORMATETC request(CLIPFORMAT format, DWORD tymed, LONG index = -1) {
    return {
        .cfFormat = format,
        .ptd = nullptr,
        .dwAspect = DVASPECT_CONTENT,
        .lindex = index,
        .tymed = tymed,
    };
}

/// The handle in the medium's union, whichever kind it is.
template <typename Handle>
[[nodiscard]] Handle handle_of(const STGMEDIUM& medium) {
    const auto bytes = std::as_bytes(std::span{&medium, 1}).subspan(offsetof(STGMEDIUM, hGlobal));
    std::array<std::byte, sizeof(std::uintptr_t)> raw{};
    std::ranges::copy(bytes.first(raw.size()), raw.begin());
    return std::bit_cast<Handle>(raw);
}

[[nodiscard]] std::string block_of(IDataObject& data, UINT format) {
    FORMATETC wanted = request(static_cast<CLIPFORMAT>(format), TYMED_HGLOBAL);
    wil::unique_stg_medium medium;
    if (FAILED(data.GetData(&wanted, &medium))) {
        return "(refused)";
    }
    auto* const memory = handle_of<HGLOBAL>(medium);
    const GlobalView view{memory};
    return {static_cast<const char*>(view.data()), GlobalSize(memory)};
}

using EverythingTest = OfferTest;

TEST_F(EverythingTest, FoldersAreListedBeforeTheirContent) {
    static_cast<void>(write_file(L"top\\inner\\b.txt", "22"));
    static_cast<void>(write_file(L"top\\a.txt", "1"));
    const std::vector roots{m_folder / L"top"};

    const auto list = list_files(roots);

    ASSERT_TRUE(list.has_value());
    ASSERT_EQ(list->files.size(), 4U);
    EXPECT_EQ(list->files.at(0).path, "top");
    EXPECT_TRUE(list->files.at(0).directory);
    for (std::size_t index = 0; index < list->files.size(); ++index) {
        const auto& file = list->files.at(index);
        const auto slash = file.path.rfind('\\');
        if (slash == std::string::npos) {
            continue;
        }
        const auto parent = file.path.substr(0, slash);
        const auto earlier = std::span{list->files}.first(index);
        EXPECT_TRUE(std::ranges::any_of(earlier, [&](const auto& other) {
            return other.directory && other.path == parent;
        })) << file.path;
    }
}

TEST_F(EverythingTest, TextIsReadOnlyWhenPasted) {
    copy_text(L"over there");
    LocalOffer local;
    const auto offer = local.capture(m_window.get());
    ASSERT_TRUE(offer.has_value());
    EXPECT_NE(offer->formats & protocol::format_bit(ClipboardFormat::Text), 0);
    EXPECT_TRUE(offer->files.empty());

    const auto data = make_remote_data(*offer, fetch_from(local));
    ASSERT_TRUE(data);
    const std::wstring_view expected{L"over there\0", 11};
    const std::string pasted = block_of(*data.get(), CF_UNICODETEXT);
    ASSERT_GE(pasted.size(), expected.size() * sizeof(wchar_t));
    EXPECT_EQ(std::memcmp(pasted.data(), expected.data(), expected.size() * sizeof(wchar_t)), 0);
}

TEST_F(EverythingTest, FormattedTextAndImagesArriveByteForByte) {
    ASSERT_NE(OpenClipboard(m_window.get()), FALSE);
    EmptyClipboard();
    const std::string rtf = "{\\rtf1 bold}";
    const std::string png = std::string{"\x89PNG\0with a zero", 15};
    add(win32_format(ClipboardFormat::Rtf), std::as_bytes(std::span{rtf.c_str(), rtf.size() + 1}));
    add(win32_format(ClipboardFormat::Png), std::as_bytes(std::span{png}));
    CloseClipboard();
    LocalOffer local;
    const auto offer = local.capture(m_window.get());
    ASSERT_TRUE(offer.has_value());

    const auto data = make_remote_data(*offer, fetch_from(local));
    ASSERT_TRUE(data);
    EXPECT_EQ(block_of(*data.get(), win32_format(ClipboardFormat::Rtf)).substr(0, rtf.size()), rtf);
    EXPECT_EQ(block_of(*data.get(), win32_format(ClipboardFormat::Png)).substr(0, png.size()), png);
}

TEST_F(EverythingTest, ALargeFileStreamsInPiecesAndKeepsItsDetails) {
    std::string content(std::size_t{700} * 1024U, '\0');
    for (std::size_t index = 0; index < content.size(); ++index) {
        content.at(index) = static_cast<char>(index * 31U % 251U);
    }
    copy_files({write_file(L"big.bin", content)});
    LocalOffer local;
    const auto offer = local.capture(m_window.get());
    ASSERT_TRUE(offer.has_value());
    ASSERT_EQ(offer->files.size(), 1U);
    const auto data = make_remote_data(*offer, fetch_from(local));

    FORMATETC names = request(
        static_cast<CLIPFORMAT>(RegisterClipboardFormatW(CFSTR_FILEDESCRIPTORW)), TYMED_HGLOBAL
    );
    wil::unique_stg_medium descriptors;
    ASSERT_EQ(data->GetData(&names, &descriptors), S_OK);
    const GlobalView view{handle_of<HGLOBAL>(descriptors)};
    FILEGROUPDESCRIPTORW group{};
    std::memcpy(&group, view.data(), sizeof(group));
    EXPECT_EQ(group.cItems, 1U);
    const FILEDESCRIPTORW& first = *std::begin(group.fgd);
    EXPECT_EQ(std::wstring_view{std::data(first.cFileName)}, L"big.bin");
    EXPECT_EQ(first.nFileSizeLow, content.size());

    FORMATETC contents = request(
        static_cast<CLIPFORMAT>(RegisterClipboardFormatW(CFSTR_FILECONTENTS)), TYMED_ISTREAM, 0
    );
    wil::unique_stg_medium stream;
    ASSERT_EQ(data->GetData(&contents, &stream), S_OK);
    std::string pasted;
    std::vector<char> piece(100'000);
    auto* const source = handle_of<IStream*>(stream);
    for (ULONG got = 1; got != 0;) {
        ASSERT_TRUE(SUCCEEDED(source->Read(piece.data(), static_cast<ULONG>(piece.size()), &got)));
        pasted.append(piece.data(), got);
    }
    EXPECT_EQ(pasted, content);
}

TEST_F(EverythingTest, APasteFailsOnceTheSourceChanged) {
    const auto path = write_file(L"note.txt", "first");
    copy_files({path});
    LocalOffer local;
    const auto offer = local.capture(m_window.get());
    ASSERT_TRUE(offer.has_value());
    const protocol::ClipboardFetch fetch{
        .request = 1,
        .offer = offer->id,
        .kind = protocol::FetchKind::File,
        .index = 0,
        .length = 100,
    };
    EXPECT_EQ(local.answer(fetch).status, protocol::FetchStatus::Ok);

    static_cast<void>(write_file(L"note.txt", "rewritten since"));
    EXPECT_EQ(local.answer(fetch).status, protocol::FetchStatus::Gone);

    copy_text(L"something else"); // the clipboard moved on
    EXPECT_EQ(local.answer(fetch).status, protocol::FetchStatus::Gone);
}

TEST_F(EverythingTest, OnlyWhatIsOfferedCanBeAskedFor) {
    copy_files({write_file(L"only.txt", "x")});
    LocalOffer local;
    const auto offer = local.capture(m_window.get());
    ASSERT_TRUE(offer.has_value());
    protocol::ClipboardFetch fetch{
        .request = 1,
        .offer = offer->id,
        .kind = protocol::FetchKind::File,
        .index = 1,
        .length = 100,
    };
    EXPECT_EQ(local.answer(fetch).status, protocol::FetchStatus::Failed);
    fetch.kind = protocol::FetchKind::Format;
    fetch.index = 0;
    EXPECT_EQ(local.answer(fetch).status, protocol::FetchStatus::Failed);
    fetch.offer = offer->id + 1;
    EXPECT_EQ(local.answer(fetch).status, protocol::FetchStatus::Gone);
}

TEST_F(EverythingTest, PrivateContentIsNeverOffered) {
    ASSERT_NE(OpenClipboard(m_window.get()), FALSE);
    EmptyClipboard();
    const std::wstring secret = L"hunter2";
    add(CF_UNICODETEXT, std::as_bytes(std::span{secret.c_str(), secret.size() + 1}));
    const DWORD no = 0;
    add(RegisterClipboardFormatW(L"CanIncludeInClipboardHistory"),
        std::as_bytes(std::span{&no, 1}));
    CloseClipboard();
    LocalOffer local;

    const auto offer = local.capture(m_window.get());

    ASSERT_TRUE(offer.has_value()); // sent, to withdraw what was offered before
    EXPECT_EQ(offer->formats, 0);
    EXPECT_TRUE(offer->files.empty());
}

} // namespace
} // namespace viewport::clipboard

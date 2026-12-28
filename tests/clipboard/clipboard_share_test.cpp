// A ClipboardShare over a real encrypted connection, with the test as the other computer.

#include "clipboard/clipboard_share.hpp"

#include <gtest/gtest.h>

#include <windows.h>

#include <wil/resource.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <variant>

#include "clipboard/win32_clipboard.hpp"
#include "common/error.hpp"
#include "crypto/secure_channel.hpp"
#include "net/endpoint.hpp"
#include "net/tcp.hpp"
#include "net/winsock.hpp"
#include "offer_fixture.hpp"
#include "protocol/bulk_messages.hpp"
#include "session/control_channel.hpp"

namespace viewport::clipboard {
namespace {

using namespace std::chrono_literals;

class ShareTest : public OfferTest {
protected:
    void SetUp() override {
        OfferTest::SetUp();
        m_winsock.emplace(net::WinsockSession::start().value());
        const auto listener = net::TcpListener::listen(net::BindScope::LoopbackOnly, 0).value();
        const net::Endpoint address{
            .address = net::Ipv4Address::loopback(),
            .port = listener.port(),
        };
        auto outgoing = net::TcpConnection::connect(address, 2s).value();
        auto incoming = listener.accept(2s).value().value();
        const auto key = [](std::byte fill) {
            crypto::Key value;
            std::ranges::fill(value.bytes(), fill);
            return value;
        };
        m_peer = std::make_unique<session::ControlChannel>(
            std::move(incoming), key(std::byte{2}), key(std::byte{1})
        );
        auto near_end = std::make_unique<session::ControlChannel>(
            std::move(outgoing), key(std::byte{1}), key(std::byte{2})
        );
        m_share.start({
            .connect = [link = std::move(near_end)] mutable
                -> Result<std::unique_ptr<session::ControlChannel>> { return std::move(link); },
            .allowed = {},
            .drops =
                {
                    .destination = [this](std::uint16_t, std::uint16_t) { return received(); },
                    .as_user = {},
                    .show_progress = false,
                },
            .copy_ahead_root = [this] { return cache(); },
        });
        std::filesystem::create_directories(received());
    }

    /// Where the share saves what is dropped.
    [[nodiscard]] std::filesystem::path received() const { return m_folder / "received"; }

    /// Where the share fetches copied files to.
    [[nodiscard]] std::filesystem::path cache() const { return m_folder / "cache"; }

    void TearDown() override {
        m_share.stop();
        OfferTest::TearDown();
    }

    /// The next message of one kind from the share; offers of an empty clipboard are skipped.
    template <typename Message>
    [[nodiscard]] std::optional<Message> next() {
        const auto deadline = std::chrono::steady_clock::now() + 10s;
        while (std::chrono::steady_clock::now() < deadline) {
            auto frame = m_peer->receive_bytes(100ms, protocol::k_max_bulk_message_size);
            if (!frame) {
                return std::nullopt;
            }
            if (!*frame) {
                continue;
            }
            auto message = protocol::decode_bulk_message(**frame);
            if (message && std::holds_alternative<Message>(*message)) {
                return std::get<Message>(std::move(*message));
            }
        }
        return std::nullopt;
    }

    void send(const protocol::BulkMessage& message) {
        ASSERT_TRUE(m_peer->send_bytes(protocol::encode_bulk_message(message)).has_value());
    }

    std::optional<net::WinsockSession> m_winsock;
    std::unique_ptr<session::ControlChannel> m_peer;
    ClipboardShare m_share;
};

TEST_F(ShareTest, ACopyHereIsAnnouncedAndServed) {
    Sleep(300); // the share starts watching
    copy_text(L"hi");
    auto offer = next<protocol::ClipboardOffer>();
    while (offer && offer->formats == 0) {
        offer = next<protocol::ClipboardOffer>();
    }
    ASSERT_TRUE(offer.has_value());

    send(
        protocol::ClipboardFetch{
            .request = 9,
            .offer = offer->id,
            .index = 0,
            .offset = 0,
            .length = 100,
        }
    );

    const auto answer = next<protocol::ClipboardData>();
    ASSERT_TRUE(answer.has_value());
    EXPECT_EQ(answer->request, 9U);
    EXPECT_EQ(answer->status, protocol::FetchStatus::Ok);
    EXPECT_EQ(answer->total, 2 * sizeof(wchar_t));
}

TEST_F(ShareTest, AFullPieceOfAFileTravels) {
    // Regression: the encryption layer once refused anything above a control message's size, so
    // no file piece arrived and the paste failed with a read error.
    const std::string content(std::size_t{protocol::k_max_bulk_read} + 100, 'v');
    Sleep(300); // the share starts watching
    copy_files({write_file(L"big.bin", content)});
    auto offer = next<protocol::ClipboardOffer>();
    while (offer && offer->files.empty()) {
        offer = next<protocol::ClipboardOffer>();
    }
    ASSERT_TRUE(offer.has_value());

    send(
        protocol::ClipboardFetch{
            .request = 1,
            .offer = offer->id,
            .kind = protocol::FetchKind::File,
            .index = 0,
            .offset = 0,
            .length = protocol::k_max_bulk_read,
        }
    );

    const auto answer = next<protocol::ClipboardData>();
    ASSERT_TRUE(answer.has_value());
    EXPECT_EQ(answer->status, protocol::FetchStatus::Ok);
    EXPECT_EQ(answer->total, content.size());
    EXPECT_EQ(answer->bytes.size(), protocol::k_max_bulk_read);
}
TEST_F(ShareTest, WhatIsDraggedHereIsOfferedAndServed) {
    Sleep(300); // the share is connected
    EXPECT_TRUE(m_share.drop({.files = {write_file(L"dragged.txt", "content")}, .x = 11, .y = 22}));

    const auto drop = next<protocol::DropOffer>();
    ASSERT_TRUE(drop.has_value());
    EXPECT_EQ(drop->x, 11);
    EXPECT_EQ(drop->y, 22);
    ASSERT_EQ(drop->offer.files.size(), 1U);
    EXPECT_EQ(drop->offer.files.front().path, "dragged.txt");

    send(
        protocol::ClipboardFetch{
            .request = 2,
            .offer = drop->offer.id,
            .kind = protocol::FetchKind::File,
            .index = 0,
            .offset = 0,
            .length = 100,
        }
    );

    const auto answer = next<protocol::ClipboardData>();
    ASSERT_TRUE(answer.has_value());
    EXPECT_EQ(answer->status, protocol::FetchStatus::Ok);
    EXPECT_EQ(answer->bytes.size(), 7U);
}

TEST_F(ShareTest, WhatTheOtherSideDropsIsSaved) {
    const std::uint32_t id = protocol::k_drop_offer_bit | 1U;
    send(
        protocol::DropOffer{
            .offer = {.id = id, .files = {{.path = "from-there.txt", .size = 3}}},
        }
    );

    const auto fetch = next<protocol::ClipboardFetch>();
    ASSERT_TRUE(fetch.has_value());
    EXPECT_EQ(fetch->offer, id);
    send(
        protocol::ClipboardData{
            .request = fetch->request,
            .status = protocol::FetchStatus::Ok,
            .total = 3,
            .bytes = {std::byte{'a'}, std::byte{'b'}, std::byte{'c'}},
        }
    );

    const auto saved = received() / "from-there.txt";
    for (int waited = 0; waited < 100; ++waited) {
        std::error_code error;
        if (std::filesystem::file_size(saved, error) == 3 && !error) {
            break;
        }
        Sleep(50);
    }
    EXPECT_EQ(std::filesystem::file_size(saved), 3U);
}
TEST_F(ShareTest, TheOtherSidesCopyIsFetchedWhenPastedAndRemovedAtTheEnd) {
    send(
        protocol::ClipboardOffer{
            .id = 3,
            .formats = protocol::format_bit(protocol::ClipboardFormat::Text),
        }
    );
    for (int wait = 0; wait < 100 && IsClipboardFormatAvailable(CF_UNICODETEXT) == FALSE; ++wait) {
        Sleep(50);
    }
    ASSERT_NE(IsClipboardFormatAvailable(CF_UNICODETEXT), FALSE);

    std::wstring pasted;
    std::thread program{[this, &pasted] { // another program pasting
        const auto clipboard = open_clipboard(m_window.get());
        HANDLE block = GetClipboardData(CF_UNICODETEXT);
        if (block != nullptr) {
            const GlobalView view{block};
            pasted = static_cast<const wchar_t*>(view.data());
        }
    }};
    const auto fetch = next<protocol::ClipboardFetch>();
    if (fetch) {
        const std::wstring text = L"from afar";
        const auto bytes = std::as_bytes(std::span{text});
        send(
            protocol::ClipboardData{
                .request = fetch->request,
                .status = protocol::FetchStatus::Ok,
                .total = bytes.size(),
                .bytes = {bytes.begin(), bytes.end()},
            }
        );
    }
    program.join();
    ASSERT_TRUE(fetch.has_value());
    EXPECT_EQ(fetch->offer, 3U);
    EXPECT_EQ(pasted, L"from afar");

    m_share.stop();
    EXPECT_EQ(IsClipboardFormatAvailable(CF_UNICODETEXT), FALSE);
}

TEST_F(ShareTest, FilesCopiedThereAreFetchedBeforeAnyPasteAndDroppedWhenReplaced) {
    send(protocol::ClipboardOffer{.id = 4, .files = {{.path = "early.txt", .size = 3}}});

    const auto fetch = next<protocol::ClipboardFetch>(); // nothing has pasted
    ASSERT_TRUE(fetch.has_value());
    EXPECT_EQ(fetch->offer, 4U);
    send(
        protocol::ClipboardData{
            .request = fetch->request,
            .status = protocol::FetchStatus::Ok,
            .total = 3,
            .bytes = {std::byte{'a'}, std::byte{'b'}, std::byte{'c'}},
        }
    );
    const auto cached = [this] {
        std::error_code error;
        const std::filesystem::recursive_directory_iterator all{cache(), error};
        return !error && std::ranges::any_of(all, [](const auto& entry) {
            std::error_code size_error;
            return entry.path().filename() == "0" && entry.file_size(size_error) == 3;
        });
    };
    for (int waited = 0; waited < 100 && !cached(); ++waited) {
        Sleep(50);
    }
    EXPECT_TRUE(cached());

    send(protocol::ClipboardOffer{.id = 5}); // cleared over there
    for (int waited = 0; waited < 100 && !std::filesystem::is_empty(cache()); ++waited) {
        Sleep(50);
    }
    EXPECT_TRUE(std::filesystem::is_empty(cache()));
}

} // namespace
} // namespace viewport::clipboard

#include "clipboard/clipboard_transfer.hpp"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <variant>
#include <vector>

#include "clipboard/clipboard_item.hpp"
#include "protocol/constants.hpp"
#include "protocol/control_messages.hpp"

namespace viewport::clipboard {
namespace {

using protocol::ClipboardChunk;
using protocol::ClipboardKind;

/// Bytes that do not compress, so that an item needs several pieces.
[[nodiscard]] std::vector<std::byte> noise(std::size_t size) {
    std::vector<std::byte> bytes(size);
    std::uint32_t state = 2'463'534'242U;
    for (auto& byte : bytes) {
        state ^= state << 13U;
        state ^= state >> 17U;
        state ^= state << 5U;
        byte = static_cast<std::byte>(state >> 24U);
    }
    return bytes;
}

[[nodiscard]] std::vector<ClipboardChunk> cut(const PackedItem& item, std::uint32_t transfer) {
    std::vector<ClipboardChunk> chunks;
    for (std::size_t offset = 0; offset < item.packed.size();) {
        chunks.push_back(make_chunk(item, transfer, offset));
        offset += chunks.back().data.size();
    }
    return chunks;
}

/// What the other side would decode from the wire, or std::nullopt if it rejects the piece.
[[nodiscard]] std::optional<ClipboardChunk> over_the_wire(const ClipboardChunk& chunk) {
    auto decoded = protocol::decode_control_message(protocol::encode_control_message(chunk));
    if (!decoded) {
        return std::nullopt;
    }
    return std::get<ClipboardChunk>(*decoded);
}

TEST(ClipboardTransferTest, ALargePictureArrivesUnchangedInPieces) {
    const ClipboardItem picture{
        .kind = ClipboardKind::Image,
        .width = 200,
        .height = 150,
        .bytes = noise(std::size_t{200} * 150 * 4),
    };
    const auto packed = pack(picture);
    ASSERT_TRUE(packed.has_value());
    const auto chunks = cut(*packed, 1);
    ASSERT_GT(chunks.size(), 2U);

    ClipboardAssembler assembler;
    std::optional<PackedItem> arrived;
    for (const auto& chunk : chunks) {
        EXPECT_FALSE(arrived.has_value());
        const auto received = over_the_wire(chunk);
        ASSERT_TRUE(received.has_value());
        arrived = assembler.add(*received);
    }
    ASSERT_TRUE(arrived.has_value());
    EXPECT_EQ(unpack(*arrived), picture);
}

TEST(ClipboardTransferTest, ANewItemAbandonsAnUnfinishedOne) {
    const auto big = pack(ClipboardItem{.bytes = noise(100'000)});
    const auto small = pack(ClipboardItem{.bytes = noise(10)});
    ASSERT_TRUE(big && small);
    ClipboardAssembler assembler;
    EXPECT_FALSE(assembler.add(cut(*big, 1).front()).has_value());
    const auto arrived = assembler.add(cut(*small, 2).front());
    ASSERT_TRUE(arrived.has_value());
    EXPECT_EQ(arrived->packed, small->packed);
}

TEST(ClipboardTransferTest, PiecesOutOfOrderOrFromAnotherItemDiscardIt) {
    const auto item = pack(ClipboardItem{.bytes = noise(100'000)});
    ASSERT_TRUE(item.has_value());
    const auto chunks = cut(*item, 1);
    ASSERT_GE(chunks.size(), 3U);

    ClipboardAssembler skipped;
    EXPECT_FALSE(skipped.add(chunks.at(0)).has_value());
    for (std::size_t index = 2; index < chunks.size(); ++index) {
        EXPECT_FALSE(skipped.add(chunks.at(index)).has_value());
    }
    EXPECT_FALSE(skipped.add(chunks.at(1)).has_value()); // already given up

    ClipboardAssembler mixed;
    EXPECT_FALSE(mixed.add(chunks.at(0)).has_value());
    ClipboardChunk stranger = chunks.at(1);
    stranger.transfer = 2;
    EXPECT_FALSE(mixed.add(stranger).has_value());
    EXPECT_FALSE(mixed.add(chunks.at(1)).has_value());

    ClipboardAssembler headless;
    EXPECT_FALSE(headless.add(chunks.at(1)).has_value()); // never saw the start
}

TEST(ClipboardTransferTest, UnpackingDemandsExactlyTheDeclaredSize) {
    auto packed = pack(ClipboardItem{.bytes = noise(1000)});
    ASSERT_TRUE(packed.has_value());
    PackedItem longer = *packed;
    longer.size += 1;
    EXPECT_FALSE(unpack(longer).has_value());
    PackedItem shorter = *packed;
    shorter.size -= 1;
    EXPECT_FALSE(unpack(shorter).has_value());
    PackedItem damaged = *packed;
    damaged.packed.resize(damaged.packed.size() / 2);
    EXPECT_FALSE(unpack(damaged).has_value());
}

TEST(ClipboardTransferTest, ItemsBeyondTheLimitsAreNotSendable) {
    EXPECT_FALSE(is_sendable(ClipboardItem{}));
    EXPECT_FALSE(is_sendable(
        ClipboardItem{.bytes = std::vector<std::byte>(protocol::k_max_clipboard_text_size + 1U)}
    ));
    EXPECT_FALSE(is_sendable(
        ClipboardItem{.kind = ClipboardKind::Image, .width = 2, .height = 2, .bytes = noise(15)}
    ));
    EXPECT_FALSE(pack(ClipboardItem{}).has_value());
}

TEST(ClipboardTransferTest, PiecesWithImpossibleSizesAreRejected) {
    const ClipboardChunk good{.size = 4, .packed_size = 4, .data = noise(4)};
    ASSERT_TRUE(over_the_wire(good).has_value());

    const auto rejected = [&good](auto change) {
        ClipboardChunk chunk = good;
        change(chunk);
        return !over_the_wire(chunk).has_value();
    };
    EXPECT_TRUE(rejected([](auto& c) { c.data.clear(); }));
    EXPECT_TRUE(rejected([](auto& c) { c.size = 0; }));
    EXPECT_TRUE(rejected([](auto& c) { c.size = protocol::k_max_clipboard_text_size + 1U; }));
    EXPECT_TRUE(rejected([](auto& c) { c.width = 1; })); // text has no shape
    EXPECT_TRUE(rejected([](auto& c) { c.packed_size = 3; }));
    EXPECT_TRUE(rejected([](auto& c) { c.offset = 1; }));
    EXPECT_TRUE(rejected([](auto& c) { c.offset = UINT32_MAX; }));
    EXPECT_TRUE(rejected([](auto& c) {
        c.packed_size = protocol::k_max_clipboard_packed_size + 1U;
    }));
    EXPECT_TRUE(rejected([](auto& c) { c.kind = static_cast<ClipboardKind>(9); }));
    EXPECT_TRUE(rejected([](auto& c) { c.kind = ClipboardKind::Image; })); // 0 x 0
    EXPECT_TRUE(rejected([](auto& c) {
        c.kind = ClipboardKind::Image;
        c.width = 65'535;
        c.height = 65'535;
        c.size = 65'535U * 65'535U * 4U; // wraps in 32 bits
    }));
}

TEST(ClipboardTransferTest, PicturesOfSixtyFourMillionPixelsAndSixteenThousandASideAreSent) {
    const auto picture = [](std::uint16_t width, std::uint16_t height) {
        return ClipboardItem{
            .kind = protocol::ClipboardKind::Image,
            .width = width,
            .height = height,
            .bytes = std::vector<std::byte>(std::size_t{width} * height * 4),
        };
    };
    const auto wide = picture(16'384, 4096);
    const auto packed = pack(wide);
    ASSERT_TRUE(packed.has_value());
    const auto back = unpack(*packed);
    ASSERT_TRUE(back.has_value());
    EXPECT_EQ(back->bytes.size(), wide.bytes.size());
    EXPECT_FALSE(is_sendable(picture(16'385, 1)));
    EXPECT_FALSE(is_sendable(picture(8193, 8192)));
}

} // namespace
} // namespace viewport::clipboard

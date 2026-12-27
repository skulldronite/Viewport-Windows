#include "common/byte_io.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <utility>
#include <vector>

namespace viewport {
namespace {

[[nodiscard]] std::vector<std::byte> bytes_of(std::initializer_list<unsigned> values) {
    std::vector<std::byte> result;
    result.reserve(values.size());
    std::ranges::transform(values, std::back_inserter(result), [](unsigned value) {
        return static_cast<std::byte>(value);
    });
    return result;
}

TEST(ByteWriterTest, WritesIntegersLittleEndian) {
    ByteWriter writer;
    writer.write<std::uint8_t>(0xAB);
    writer.write<std::uint16_t>(0x1234);
    writer.write<std::uint32_t>(0xDEADBEEF);
    const auto expected = bytes_of({0xAB, 0x34, 0x12, 0xEF, 0xBE, 0xAD, 0xDE});
    EXPECT_EQ(std::vector<std::byte>(writer.view().begin(), writer.view().end()), expected);
}

TEST(ByteWriterTest, WritesSignedTwosComplement) {
    ByteWriter writer;
    writer.write<std::int16_t>(-2);
    EXPECT_EQ(std::move(writer).take(), bytes_of({0xFE, 0xFF}));
}

TEST(ByteWriterTest, TakeEmptiesTheWriter) {
    ByteWriter writer;
    writer.write_bool(true);
    const auto taken = std::move(writer).take();
    EXPECT_EQ(taken.size(), 1U);
}

TEST(ByteReaderTest, RoundTripsEveryWidth) {
    ByteWriter writer;
    writer.write<std::uint8_t>(std::numeric_limits<std::uint8_t>::max());
    writer.write<std::uint16_t>(0xBEEF);
    writer.write<std::uint32_t>(0x01020304);
    writer.write<std::uint64_t>(0x0102030405060708ULL);
    writer.write<std::int32_t>(std::numeric_limits<std::int32_t>::min());
    writer.write<std::int64_t>(-1);
    writer.write_bool(false);
    writer.write_bool(true);

    ByteReader reader{writer.view()};
    EXPECT_EQ(reader.read<std::uint8_t>(), std::numeric_limits<std::uint8_t>::max());
    EXPECT_EQ(reader.read<std::uint16_t>(), 0xBEEF);
    EXPECT_EQ(reader.read<std::uint32_t>(), 0x01020304U);
    EXPECT_EQ(reader.read<std::uint64_t>(), 0x0102030405060708ULL);
    EXPECT_EQ(reader.read<std::int32_t>(), std::numeric_limits<std::int32_t>::min());
    EXPECT_EQ(reader.read<std::int64_t>(), -1);
    EXPECT_EQ(reader.read_bool(), false);
    EXPECT_EQ(reader.read_bool(), true);
    EXPECT_TRUE(reader.empty());
}

TEST(ByteReaderTest, ShortReadFailsWithoutConsuming) {
    const auto data = bytes_of({0x01, 0x02, 0x03});
    ByteReader reader{data};
    EXPECT_FALSE(reader.read<std::uint32_t>().has_value());
    EXPECT_EQ(reader.position(), 0U);
    EXPECT_EQ(reader.read<std::uint16_t>(), 0x0201);
    EXPECT_FALSE(reader.read<std::uint16_t>().has_value());
    EXPECT_EQ(reader.remaining(), 1U);
}

TEST(ByteReaderTest, EmptyInputFailsEveryRead) {
    ByteReader reader{std::span<const std::byte>{}};
    EXPECT_FALSE(reader.read<std::uint8_t>().has_value());
    EXPECT_FALSE(reader.read_bool().has_value());
    EXPECT_FALSE(reader.read_bytes(1).has_value());
    EXPECT_TRUE(reader.read_bytes(0).has_value());
    EXPECT_TRUE(reader.empty());
}

TEST(ByteReaderTest, BoolRejectsValuesOtherThanZeroOrOne) {
    const auto data = bytes_of({0x02});
    ByteReader reader{data};
    EXPECT_FALSE(reader.read_bool().has_value());
    EXPECT_EQ(reader.position(), 0U);
}

TEST(ByteReaderTest, ReadBytesBorrowsFromInput) {
    const auto data = bytes_of({0x10, 0x20, 0x30, 0x40});
    ByteReader reader{data};
    const auto first = reader.read_bytes(3);
    ASSERT_TRUE(first.has_value());
    EXPECT_EQ(first->data(), data.data());
    EXPECT_EQ(first->size(), 3U);
    EXPECT_FALSE(reader.read_bytes(2).has_value());
    EXPECT_EQ(reader.remaining(), 1U);
}

TEST(ByteReaderTest, ReadRemainingConsumesTheRest) {
    const auto data = bytes_of({0x01, 0x02, 0x03});
    ByteReader reader{data};
    ASSERT_TRUE(reader.read<std::uint8_t>().has_value());
    const auto rest = reader.read_remaining();
    EXPECT_EQ(rest.size(), 2U);
    EXPECT_TRUE(reader.empty());
    EXPECT_TRUE(reader.read_remaining().empty());
}

TEST(ByteReaderTest, IsUsableInConstantExpressions) {
    static constexpr std::array k_data{std::byte{0x34}, std::byte{0x12}};
    constexpr auto k_value = [] {
        ByteReader reader{k_data};
        return reader.read<std::uint16_t>();
    }();
    static_assert(k_value == 0x1234);
}

} // namespace
} // namespace viewport

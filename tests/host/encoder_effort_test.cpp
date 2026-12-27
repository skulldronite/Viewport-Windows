#include "host/video/encoder_effort.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>

namespace viewport::host {
namespace {

TEST(EncoderEffortTest, AmdSharesItsThreePresets) {
    using enum AmfPreset;
    constexpr std::array k_expected{Speed, Speed, Speed, Balanced, Balanced, Quality, Quality};
    for (std::size_t index = 0; index < k_expected.size(); ++index) {
        const auto effort = static_cast<std::uint8_t>(index + 1);
        EXPECT_EQ(amf_preset(effort), k_expected.at(index)) << "effort " << index + 1;
    }
}

TEST(EncoderEffortTest, IntelRunsTheOtherWay) {
    EXPECT_EQ(qsv_target_usage(1), 7);
    EXPECT_EQ(qsv_target_usage(4), 4);
    EXPECT_EQ(qsv_target_usage(7), 1);
}

} // namespace
} // namespace viewport::host

#include "client/video/decoder_choice.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <ios>

namespace viewport::client {
namespace {

constexpr std::uint32_t k_intel = 0x8086;
constexpr std::uint32_t k_nvidia = 0x10DE;
constexpr std::uint32_t k_amd = 0x1002;

TEST(DecoderChoiceTest, IvyBridgeGraphicsDecodeOnTheProcessor) {
    // HD 2500 and HD 4000: desktop, mobile (the Dell's i3-3217U is 0x0166) and server parts.
    constexpr std::array<std::uint32_t, 6> k_ivy_bridge{
        0x0152,
        0x0156,
        0x015A,
        0x0162,
        0x0166,
        0x016A,
    };
    for (const std::uint32_t device : k_ivy_bridge) {
        const DecoderChoice choice = choose_decoder(k_intel, device);
        EXPECT_EQ(choice.kind, DecoderKind::Software) << std::hex << device;
        EXPECT_FALSE(choice.reason.empty()) << std::hex << device;
    }
}

TEST(DecoderChoiceTest, OtherGpusDecodeInHardware) {
    constexpr std::uint32_t k_hd_520 = 0x1916;    // the ThinkPad's Skylake graphics
    constexpr std::uint32_t k_hd_4600 = 0x0416;   // Haswell, the generation after Ivy Bridge
    constexpr std::uint32_t k_rtx_2080s = 0x1E81; // the host PC
    EXPECT_EQ(choose_decoder(k_intel, k_hd_520).kind, DecoderKind::Hardware);
    EXPECT_EQ(choose_decoder(k_intel, k_hd_4600).kind, DecoderKind::Hardware);
    EXPECT_EQ(choose_decoder(k_nvidia, k_rtx_2080s).kind, DecoderKind::Hardware);
    EXPECT_TRUE(choose_decoder(k_intel, k_hd_520).reason.empty());
}

TEST(DecoderChoiceTest, HaswellAndBroadwellOnlyEmulateHevc) {
    // HD 4400 (the HP), HD 4600, HD 4400 ultrabook, Iris Pro 5200, HD 5500 (Broadwell).
    constexpr std::array<std::uint32_t, 5> k_hybrid{0x041E, 0x0416, 0x0A16, 0x0D22, 0x1616};
    for (const std::uint32_t device : k_hybrid) {
        EXPECT_TRUE(has_hybrid_hevc(k_intel, device)) << std::hex << device;
    }
}

TEST(DecoderChoiceTest, OtherGpusKeepHevc) {
    // HD 520, UHD 605 (Apollo Lake, whose ID resembles Haswell's), Iris Xe.
    constexpr std::array<std::uint32_t, 3> k_real_engine{0x1916, 0x0A84, 0x9A49};
    for (const std::uint32_t device : k_real_engine) {
        EXPECT_FALSE(has_hybrid_hevc(k_intel, device)) << std::hex << device;
    }
    EXPECT_FALSE(has_hybrid_hevc(k_nvidia, 0x041E));
    EXPECT_FALSE(has_hybrid_hevc(k_amd, 0x1616));
}

TEST(DecoderChoiceTest, DeviceIdsOnlyCountForIntel) {
    constexpr std::uint32_t k_hd_4000_mobile = 0x0166;
    EXPECT_EQ(choose_decoder(k_amd, k_hd_4000_mobile).kind, DecoderKind::Hardware);
    EXPECT_EQ(choose_decoder(k_nvidia, k_hd_4000_mobile).kind, DecoderKind::Hardware);
    EXPECT_EQ(choose_decoder(0, 0).kind, DecoderKind::Hardware);
}

} // namespace
} // namespace viewport::client

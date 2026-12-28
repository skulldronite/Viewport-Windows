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

struct Chip {
    std::uint32_t vendor;
    std::uint32_t device;
    const char* name;
};

TEST(DecoderChoiceTest, ChipsWithoutAWholeHevcEngineAreListed) {
    constexpr std::array k_chips{
        // HD 4400 (the HP), HD 4600, HD 4400 ultrabook, Iris Pro 5200, HD 5500 (Broadwell).
        Chip{.vendor = k_intel, .device = 0x041E, .name = "HD 4400"},
        Chip{.vendor = k_intel, .device = 0x0416, .name = "HD 4600"},
        Chip{.vendor = k_intel, .device = 0x0A16, .name = "HD 4400 ultrabook"},
        Chip{.vendor = k_intel, .device = 0x0D22, .name = "Iris Pro 5200"},
        Chip{.vendor = k_intel, .device = 0x1616, .name = "HD 5500"},
        Chip{.vendor = k_nvidia, .device = 0x1180, .name = "GTX 680"},
        Chip{.vendor = k_nvidia, .device = 0x1340, .name = "830M"},
        Chip{.vendor = k_nvidia, .device = 0x1380, .name = "GTX 750 Ti"},
        Chip{.vendor = k_nvidia, .device = 0x13C0, .name = "GTX 980"},
        Chip{.vendor = k_nvidia, .device = 0x13C2, .name = "GTX 970"},
        Chip{.vendor = k_nvidia, .device = 0x13D7, .name = "GTX 980M"},
        Chip{.vendor = k_nvidia, .device = 0x13D8, .name = "GTX 970M"},
        Chip{.vendor = k_nvidia, .device = 0x13D9, .name = "GTX 965M"},
        Chip{.vendor = k_nvidia, .device = 0x13FB, .name = "Quadro M5500"},
        Chip{.vendor = k_nvidia, .device = 0x1617, .name = "GTX 980M"},
        Chip{.vendor = k_nvidia, .device = 0x1618, .name = "GTX 970M"},
        Chip{.vendor = k_nvidia, .device = 0x1619, .name = "GTX 965M"},
        Chip{.vendor = k_nvidia, .device = 0x161A, .name = "GTX 980 Mobile"},
        Chip{.vendor = k_nvidia, .device = 0x1667, .name = "GTX 965M"},
        Chip{.vendor = k_nvidia, .device = 0x1676, .name = "Quadro M2200"},
        Chip{.vendor = k_nvidia, .device = 0x174D, .name = "MX130"},
        Chip{.vendor = k_nvidia, .device = 0x179C, .name = "940MX"},
        Chip{.vendor = k_nvidia, .device = 0x17C2, .name = "Titan X"},
        Chip{.vendor = k_nvidia, .device = 0x17C8, .name = "GTX 980 Ti"},
        Chip{.vendor = k_nvidia, .device = 0x17F0, .name = "Quadro M6000"},
        Chip{.vendor = k_amd, .device = 0x130F, .name = "Kaveri"},
        Chip{.vendor = k_amd, .device = 0x6610, .name = "Oland"},
        Chip{.vendor = k_amd, .device = 0x6658, .name = "Bonaire"},
        Chip{.vendor = k_amd, .device = 0x6798, .name = "Tahiti"},
        Chip{.vendor = k_amd, .device = 0x67B0, .name = "Hawaii"},
        Chip{.vendor = k_amd, .device = 0x6810, .name = "Pitcairn"},
        Chip{.vendor = k_amd, .device = 0x683F, .name = "Cape Verde"},
        Chip{.vendor = k_amd, .device = 0x6898, .name = "Evergreen"},
        Chip{.vendor = k_amd, .device = 0x6939, .name = "Tonga"},
        Chip{.vendor = k_amd, .device = 0x9830, .name = "Kabini"},
        Chip{.vendor = k_amd, .device = 0x9851, .name = "Mullins"},
        Chip{.vendor = k_amd, .device = 0x9900, .name = "Trinity"},
    };
    for (const Chip& chip : k_chips) {
        EXPECT_TRUE(lacks_hevc_engine(chip.vendor, chip.device)) << chip.name;
    }
}

TEST(DecoderChoiceTest, ChipsWithAHevcEngineKeepIt) {
    constexpr std::array k_chips{
        Chip{.vendor = k_intel, .device = 0x1916, .name = "HD 520"},
        // Apollo Lake, whose ID resembles Haswell's.
        Chip{.vendor = k_intel, .device = 0x0A84, .name = "UHD 605"},
        Chip{.vendor = k_intel, .device = 0x9A49, .name = "Iris Xe"},
        Chip{.vendor = k_nvidia, .device = 0x1401, .name = "GTX 960"},
        Chip{.vendor = k_nvidia, .device = 0x1402, .name = "GTX 950"},
        Chip{.vendor = k_nvidia, .device = 0x1407, .name = "GTX 750 v2"},
        Chip{.vendor = k_nvidia, .device = 0x1427, .name = "GTX 965M, GM206"},
        Chip{.vendor = k_nvidia, .device = 0x1B80, .name = "GTX 1080"},
        Chip{.vendor = k_nvidia, .device = 0x1E81, .name = "RTX 2080 Super"},
        Chip{.vendor = k_amd, .device = 0x7300, .name = "Fiji"},
        Chip{.vendor = k_amd, .device = 0x9874, .name = "Carrizo"},
        Chip{.vendor = k_amd, .device = 0x98E4, .name = "Stoney"},
        Chip{.vendor = k_amd, .device = 0x67DF, .name = "Polaris 10"},
        Chip{.vendor = k_amd, .device = 0x699F, .name = "Polaris 12"},
        Chip{.vendor = k_amd, .device = 0x687F, .name = "Vega 10"},
        Chip{.vendor = k_amd, .device = 0x66AF, .name = "Vega 20"},
        Chip{.vendor = k_amd, .device = 0x694C, .name = "Vega M"},
        Chip{.vendor = k_amd, .device = 0x15D8, .name = "Picasso"},
    };
    for (const Chip& chip : k_chips) {
        EXPECT_FALSE(lacks_hevc_engine(chip.vendor, chip.device)) << chip.name;
    }
}
TEST(DecoderChoiceTest, DeviceIdsOnlyCountForIntel) {
    constexpr std::uint32_t k_hd_4000_mobile = 0x0166;
    EXPECT_EQ(choose_decoder(k_amd, k_hd_4000_mobile).kind, DecoderKind::Hardware);
    EXPECT_EQ(choose_decoder(k_nvidia, k_hd_4000_mobile).kind, DecoderKind::Hardware);
    EXPECT_EQ(choose_decoder(0, 0).kind, DecoderKind::Hardware);
}

} // namespace
} // namespace viewport::client

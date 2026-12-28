#include "client/video/decoder_choice.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <span>

namespace viewport::client {

namespace {

constexpr std::uint32_t k_intel = 0x8086;
constexpr std::uint32_t k_nvidia = 0x10DE;
constexpr std::uint32_t k_amd = 0x1002;

struct DeviceRange {
    std::uint32_t first;
    std::uint32_t last;
};

// The ranges below are from the PCI ID database (pci-ids.ucw.cz), read on 2026-12-28.

/// NVIDIA chips without a whole HEVC engine: all before GM206 (the GTX 950 and 960, 0x1400 to
/// 0x143F), and the GM204 and GM200 (GTX 970 to Titan X) and late GM107 and GM108 parts that are
/// numbered above it.
constexpr auto k_nvidia_without_hevc = std::to_array<DeviceRange>({
    {.first = 0x0000, .last = 0x13FF}, // Fermi, Kepler, GM107, GM108, GM204
    {.first = 0x1613, .last = 0x161A}, // GM204, mobile and server
    {.first = 0x1667, .last = 0x1667}, // GM204, GTX 965M
    {.first = 0x1676, .last = 0x1676}, // GM204, Quadro M2200
    {.first = 0x174D, .last = 0x174E}, // GM108, MX110 and MX130
    {.first = 0x1789, .last = 0x1789}, // GM107, GRID M3
    {.first = 0x179C, .last = 0x179C}, // GM107, 940MX
    {.first = 0x17C0, .last = 0x17FF}, // GM200: Titan X, 980 Ti, Quadro M6000
});

/// AMD chips older than Carrizo (0x9874) and Fiji (0x7300).
constexpr auto k_amd_without_hevc = std::to_array<DeviceRange>({
    {.first = 0x1304, .last = 0x131D}, // Kaveri
    {.first = 0x6600, .last = 0x667F}, // Oland, Bonaire, Hainan
    {.first = 0x6700, .last = 0x679F}, // Northern Islands, Tahiti
    {.first = 0x67A0, .last = 0x67BF}, // Hawaii
    {.first = 0x6800, .last = 0x685F}, // Pitcairn, Cape Verde, Turks
    {.first = 0x6880, .last = 0x693F}, // Evergreen, Topaz, Tonga
    {.first = 0x9400, .last = 0x964F}, // TeraScale cards, Llano
    {.first = 0x9700, .last = 0x971F}, // RS780 and RS880 chipsets
    {.first = 0x9802, .last = 0x980A}, // Wrestler
    {.first = 0x9830, .last = 0x983F}, // Kabini
    {.first = 0x9850, .last = 0x985F}, // Mullins
    {.first = 0x9900, .last = 0x991D}, // Trinity, Richland
    {.first = 0x9990, .last = 0x99A4}, // Trinity 2
});

[[nodiscard]] bool listed(std::span<const DeviceRange> ranges, std::uint32_t device_id) noexcept {
    return std::ranges::any_of(ranges, [device_id](const DeviceRange& range) {
        return device_id >= range.first && device_id <= range.last;
    });
}

/// Intel Ivy Bridge (Gen7) graphics, desktop / mobile / server parts:
/// HD 2500 (GT1) 0x0152 / 0x0156 / 0x015A, HD 4000 and P4000 (GT2) 0x0162 / 0x0166 / 0x016A.
constexpr std::array<std::uint32_t, 6> k_ivy_bridge{
    0x0152,
    0x0156,
    0x015A,
    0x0162,
    0x0166,
    0x016A,
};

/// Intel Haswell and Broadwell device IDs share their high byte: 0x04xx desktop, 0x0Axx
/// ultrabook, 0x0Cxx development, 0x0Dxx high-end (Haswell) and 0x16xx (Broadwell).
[[nodiscard]] bool is_haswell_or_broadwell(std::uint32_t device_id) noexcept {
    constexpr std::uint32_t k_family_mask = 0xFF00;
    constexpr std::uint32_t k_haswell_desktop = 0x0400;
    constexpr std::uint32_t k_haswell_ultrabook = 0x0A00;
    constexpr std::uint32_t k_haswell_development = 0x0C00;
    constexpr std::uint32_t k_haswell_high_end = 0x0D00;
    constexpr std::uint32_t k_broadwell = 0x1600;
    // Later chips reuse 0x0Axx above this (Apollo Lake's 0x0A84 has a real HEVC engine).
    constexpr std::uint32_t k_last_haswell_model = 0x2E;
    const std::uint32_t family = device_id & k_family_mask;
    if (family == k_broadwell) {
        return true;
    }
    const bool haswell_family = family == k_haswell_desktop || family == k_haswell_ultrabook
                                || family == k_haswell_development || family == k_haswell_high_end;
    return haswell_family && (device_id & ~k_family_mask) <= k_last_haswell_model;
}

} // namespace

DecoderChoice choose_decoder(std::uint32_t vendor_id, std::uint32_t device_id) noexcept {
    if (vendor_id == k_intel && std::ranges::find(k_ivy_bridge, device_id) != k_ivy_bridge.end()) {
        return DecoderChoice{
            .kind = DecoderKind::Software,
            .reason = "Intel Ivy Bridge graphics (HD 2500/HD 4000) show hardware-decoded video "
                      "late",
        };
    }
    return DecoderChoice{.kind = DecoderKind::Hardware, .reason = {}};
}

bool lacks_hevc_engine(std::uint32_t vendor_id, std::uint32_t device_id) noexcept {
    switch (vendor_id) {
        case k_intel:
            return is_haswell_or_broadwell(device_id);
        case k_nvidia:
            return listed(k_nvidia_without_hevc, device_id);
        case k_amd:
            return listed(k_amd_without_hevc, device_id);
        default:
            return false;
    }
}

} // namespace viewport::client

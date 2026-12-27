#include "client/video/decoder_choice.hpp"

#include <algorithm>
#include <array>
#include <cstdint>

namespace viewport::client {

namespace {

constexpr std::uint32_t k_intel = 0x8086;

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

bool has_hybrid_hevc(std::uint32_t vendor_id, std::uint32_t device_id) noexcept {
    return vendor_id == k_intel && is_haswell_or_broadwell(device_id);
}

} // namespace viewport::client

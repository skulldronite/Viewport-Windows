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

} // namespace viewport::client

// Chooses where the client decodes video: on the GPU's video engine (the normal case), or on the
// processor for graphics hardware known to misbehave with hardware decoding.
//
// On the list: Intel Ivy Bridge graphics (HD 2500 and HD 4000; Windows 10 driver 10.18.10.x,
// the last one Intel made for them). When its hardware video decoder and flip-model
// presentation are used together, pictures reach the screen late (typed text appears hundreds of
// milliseconds late, changed areas jump back), although every API measurement says they were
// presented on time. Decoding on the processor fixed it completely on a Dell with an i3-3217U,
// which decodes 1366x768 H.264 at ~11 Mbps in 2-4 ms.
//
// GPUs are matched by PCI vendor and device ID (DXGI_ADAPTER_DESC), not by name.

#pragma once

#include <cstdint>
#include <string_view>

namespace viewport::client {

/// Where pictures are decoded.
enum class DecoderKind : std::uint8_t {
    Hardware, ///< The GPU's video engine (D3D11VA): the normal case.
    Software, ///< The processor (FFmpeg), for GPUs whose hardware decoding misbehaves.
};

struct DecoderChoice {
    DecoderKind kind = DecoderKind::Hardware;
    /// Why the processor decodes, in plain English for the log; empty for hardware decoding.
    std::string_view reason;
};

/// The decoder to use on the GPU with these PCI IDs.
[[nodiscard]] DecoderChoice
choose_decoder(std::uint32_t vendor_id, std::uint32_t device_id) noexcept;

/// True if the GPU has no whole HEVC video engine, so that a driver offering HEVC decoding
/// emulates it, or part of it, on shaders and the processor: Intel 5th generation and older,
/// NVIDIA before GM206 as well as GM204 and GM200, AMD before Carrizo and Fiji. Too slow for a
/// live stream; the client should ask for H.264 there.
[[nodiscard]] bool lacks_hevc_engine(std::uint32_t vendor_id, std::uint32_t device_id) noexcept;
} // namespace viewport::client

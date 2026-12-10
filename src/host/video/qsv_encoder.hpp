// Intel's hardware encoder (Quick Sync) through the oneVPL dispatcher, with the settings shared
// by every encoder (see video_encoder.hpp). The dispatcher loads whichever runtime Intel's
// display driver installed: oneVPL on newer chips, the older Media SDK on HD 4000 to HD 620.
//
// The NV12 picture is handed over in system memory: each frame is copied from the texture
// given at creation to the processor (on an integrated GPU that memory is shared, so this costs
// about 1-2 ms). That avoids a Direct3D frame allocator, the part of Quick Sync that differs
// most between chip generations. The oneVPL headers stay inside qsv_encoder.cpp.

#pragma once

#include <d3d11.h>

#include <cstdint>
#include <memory>
#include <string_view>

#include "common/error.hpp"
#include "host/broker/stream_config.hpp"
#include "host/video/gpu_device.hpp"
#include "host/video/video_encoder.hpp"

namespace viewport::host {

/// Whether an Intel chip (PCI device id) encodes HEVC fast enough to stream. 6th-generation
/// chips (Skylake, HD 510-580, ids 0x19xx) encode HEVC on their shared graphics cores rather
/// than a dedicated circuit: about 20-30 ms per 1080p frame, too slow for 60 fps, while their
/// H.264 circuit is quick. Dedicated HEVC circuits arrived with the 7th generation.
[[nodiscard]] constexpr bool streams_hevc_well(std::uint32_t intel_device_id) noexcept {
    constexpr std::uint32_t k_family_mask = 0xFF00;
    constexpr std::uint32_t k_skylake_family = 0x1900;
    return (intel_device_id & k_family_mask) != k_skylake_family;
}

class QsvEncoder final : public VideoEncoder {
public:
    /// The codecs Quick Sync offers on `gpu` (none without Intel's runtime; no HEVC where it
    /// would be too slow, see streams_hevc_well), with the runtime's version and the reasons
    /// for any refusal.
    [[nodiscard]] static EncoderProbe probe(const GpuDevice& gpu);

    /// `input` must be an NV12 texture on `gpu`'s device of the settings' size.
    [[nodiscard]] static Result<std::unique_ptr<QsvEncoder>>
    create(const GpuDevice& gpu, const EncoderSettings& settings, ID3D11Texture2D& input);

    QsvEncoder(const QsvEncoder&) = delete;
    QsvEncoder& operator=(const QsvEncoder&) = delete;
    QsvEncoder(QsvEncoder&&) = delete;
    QsvEncoder& operator=(QsvEncoder&&) = delete;
    ~QsvEncoder() override;

    [[nodiscard]] Result<EncodedFrame> encode(bool keyframe) override;
    [[nodiscard]] const EncoderSettings& settings() const noexcept override { return m_settings; }
    [[nodiscard]] std::string_view name() const noexcept override { return "Quick Sync"; }

private:
    struct State; ///< oneVPL session, surface and bitstream buffers.

    QsvEncoder(const EncoderSettings& settings, std::unique_ptr<State> state) noexcept;

    /// Copies the input texture into the encoder's input surface.
    [[nodiscard]] Status upload();

    EncoderSettings m_settings;
    std::unique_ptr<State> m_state;
};

} // namespace viewport::host

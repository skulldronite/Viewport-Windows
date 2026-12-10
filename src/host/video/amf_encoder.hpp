// AMD's hardware encoder through AMF (Advanced Media Framework), with the settings shared by
// every encoder (see video_encoder.hpp) on top of AMF's ultra-low-latency usage. It reads the
// D3D11 NV12 texture given at creation in place.
//
// The runtime (amfrt64.dll) comes with AMD's display driver and is loaded from System32 only.
// The AMF headers stay inside amf_encoder.cpp.

#pragma once

#include <d3d11.h>

#include <memory>
#include <string_view>

#include "common/error.hpp"
#include "host/broker/stream_config.hpp"
#include "host/video/gpu_device.hpp"
#include "host/video/video_encoder.hpp"

namespace viewport::host {

class AmfEncoder final : public VideoEncoder {
public:
    /// The codecs AMF offers on `gpu` (none without AMD's runtime), with refusal reasons.
    [[nodiscard]] static EncoderProbe probe(const GpuDevice& gpu);

    [[nodiscard]] static Result<std::unique_ptr<AmfEncoder>>
    create(const GpuDevice& gpu, const EncoderSettings& settings, ID3D11Texture2D& input);

    AmfEncoder(const AmfEncoder&) = delete;
    AmfEncoder& operator=(const AmfEncoder&) = delete;
    AmfEncoder(AmfEncoder&&) = delete;
    AmfEncoder& operator=(AmfEncoder&&) = delete;
    ~AmfEncoder() override;

    [[nodiscard]] Result<EncodedFrame> encode(bool keyframe) override;
    [[nodiscard]] const EncoderSettings& settings() const noexcept override { return m_settings; }
    [[nodiscard]] std::string_view name() const noexcept override { return "AMF"; }

private:
    struct State; ///< AMF objects (keeps the AMF headers out of this file).

    AmfEncoder(const EncoderSettings& settings, std::unique_ptr<State> state) noexcept;

    EncoderSettings m_settings;
    std::unique_ptr<State> m_state;
};

} // namespace viewport::host

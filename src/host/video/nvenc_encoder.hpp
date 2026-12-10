// NVIDIA's hardware encoder (NVENC), with the settings shared by every encoder (see
// video_encoder.hpp) on top of NVIDIA's ultra-low-latency tuning. It reads the D3D11 NV12
// texture registered at creation in place.

#pragma once

#include <d3d11.h>

#include <ffnvcodec/nvEncodeAPI.h>

#include <cstdint>
#include <memory>
#include <string_view>

#include "common/error.hpp"
#include "host/broker/stream_config.hpp"
#include "host/video/gpu_device.hpp"
#include "host/video/nvenc_library.hpp"
#include "host/video/video_encoder.hpp"
#include "protocol/control_messages.hpp"

namespace viewport::host {

class NvencEncoder final : public VideoEncoder {
public:
    /// The codecs NVENC offers on `gpu` (none if it cannot open a session there), with the
    /// reason when it offers none.
    [[nodiscard]] static EncoderProbe probe(const NvencLibrary& library, const GpuDevice& gpu);

    [[nodiscard]] static Result<std::unique_ptr<NvencEncoder>> create(
        std::shared_ptr<const NvencLibrary> library,
        const GpuDevice& gpu,
        const EncoderSettings& settings,
        ID3D11Texture2D& input
    );

    NvencEncoder(const NvencEncoder&) = delete;
    NvencEncoder& operator=(const NvencEncoder&) = delete;
    NvencEncoder(NvencEncoder&&) = delete;
    NvencEncoder& operator=(NvencEncoder&&) = delete;
    ~NvencEncoder() override;

    [[nodiscard]] Result<EncodedFrame> encode(bool keyframe) override;
    [[nodiscard]] const EncoderSettings& settings() const noexcept override { return m_settings; }
    [[nodiscard]] std::string_view name() const noexcept override { return "NVENC"; }

private:
    NvencEncoder(std::shared_ptr<const NvencLibrary> library, const EncoderSettings& settings);

    [[nodiscard]] Status open(const GpuDevice& gpu);
    [[nodiscard]] Status initialise();
    [[nodiscard]] Status register_input(ID3D11Texture2D& input);

    std::shared_ptr<const NvencLibrary> m_library;
    EncoderSettings m_settings;
    void* m_session = nullptr;
    NV_ENC_REGISTERED_PTR m_input = nullptr;
    NV_ENC_OUTPUT_PTR m_bitstream = nullptr;
    std::uint64_t m_frame_index = 0;
};

} // namespace viewport::host

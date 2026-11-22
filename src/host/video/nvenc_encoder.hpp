// Hardware H.264 / HEVC encoding with NVENC, tuned for interactive streaming.
//
// Low-latency settings: NVIDIA's ultra-low-latency tuning, no B-frames and no lookahead (no frame
// is ever held back waiting for later frames), constant bitrate with a one-frame VBV buffer (a
// frame never waits in a rate-control queue), and an infinite GOP: keyframes only when asked
// for. Parameter sets are repeated with every keyframe so a client can always resynchronise.
// The stream is tagged BT.709 limited range, matching Nv12Converter.
//
// The encoder reads the NV12 texture registered at creation; it encodes synchronously.

#pragma once

#include <d3d11.h>

#include <ffnvcodec/nvEncodeAPI.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include "common/error.hpp"
#include "host/video/gpu_device.hpp"
#include "host/video/nvenc_library.hpp"
#include "protocol/control_messages.hpp"

namespace viewport::host {

struct EncoderSettings {
    protocol::Codec codec = protocol::Codec::Hevc;
    std::uint16_t width = 0; ///< Must match the input texture.
    std::uint16_t height = 0;
    std::uint8_t frame_rate = 0;
    std::uint32_t bitrate_kbps = 0;
};

struct EncodedFrame {
    std::vector<std::byte> data; ///< Annex B bitstream for one picture.
    bool keyframe = false;
};

class NvencEncoder {
public:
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
    ~NvencEncoder();

    /// Encodes the input texture's current contents. `keyframe` forces an IDR picture with
    /// parameter sets (used for the first frame and on request after packet loss).
    [[nodiscard]] Result<EncodedFrame> encode(bool keyframe);

    [[nodiscard]] const EncoderSettings& settings() const noexcept { return m_settings; }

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

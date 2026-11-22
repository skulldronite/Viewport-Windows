// Hardware H.264 / HEVC encoding with NVENC, tuned for interactive streaming.
//
// Low-latency settings: NVIDIA's ultra-low-latency tuning, no B-frames and no lookahead (no frame
// is ever held back waiting for later frames), constant bitrate, and an infinite GOP: keyframes
// only when asked for. Parameter sets are repeated with every keyframe so a client can always
// resynchronise.
//
// The rate-control (VBV) buffer holds k_vbv_frames frames' worth of bits. With only one frame's
// worth, a big change (the Start menu opening, a moving face-cam) cannot fit into one frame at
// low bitrates: the encoder runs out of bits partway down the picture and leaves the rest
// unchanged until later frames catch up, which looks like tearing in the changed area. With a
// few frames of headroom such a frame is complete, just larger; quiet frames that follow pay the
// bits back, so the average stays at the fixed bitrate.
//
// H.264 frames are predicted from the previous frame only (one reference frame). With NVENC's
// default of three, some older hardware decoders (seen on an Intel HD 4000, Windows 10 driver)
// ordered the references wrongly around the frame counter's wrap (every 256 frames, ~4 s at
// 60 fps) and briefly showed changing areas a few frames in the past. With a single reference
// there is nothing to order; for desktop content the compression cost is negligible.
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

/// Rate-control buffer, in frames' worth of the bitrate (see above).
inline constexpr std::uint32_t k_vbv_frames = 4;

/// The VBV buffer size in bits for a bitrate and frame rate (frame_rate must not be 0).
[[nodiscard]] constexpr std::uint32_t
vbv_buffer_bits(std::uint32_t bitrate_kbps, std::uint8_t frame_rate) noexcept {
    constexpr std::uint64_t k_bits_per_kilobit = 1000;
    return static_cast<std::uint32_t>(
        std::uint64_t{bitrate_kbps} * k_bits_per_kilobit * k_vbv_frames / frame_rate
    );
}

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

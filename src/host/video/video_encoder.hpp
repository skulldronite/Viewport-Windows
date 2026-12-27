// What every hardware encoder (NVIDIA NVENC, AMD AMF, Intel Quick Sync) offers the streamer.
//
// All of them use the same low-latency settings: no B-frames and no lookahead (no frame is held
// back waiting for later ones), constant bitrate, keyframes only when asked for (each with its
// parameter sets, so a client can always resynchronise), BT.709 limited range as Nv12Converter
// produces.
//
// The rate-control (VBV) buffer holds k_vbv_frames frames' worth of bits. With only one frame's
// worth, a big change (the Start menu opening, a moving face-cam) cannot fit into one frame at
// low bitrates: the encoder runs out of bits partway down the picture and leaves the rest
// unchanged until later frames catch up, which looks like tearing in the changed area. With a
// few frames of headroom such a frame is complete, just larger; quiet frames that follow pay the
// bits back, so the average stays at the fixed bitrate.
//
// An encoder reads the NV12 texture it was created with (on its own GPU) and encodes
// synchronously: encode() returns the finished frame.

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "common/error.hpp"
#include "host/broker/stream_config.hpp"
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
    std::uint8_t effort = protocol::k_default_encoder_effort; ///< See encoder_effort.hpp.

    [[nodiscard]] constexpr bool valid() const noexcept {
        return width != 0 && height != 0 && frame_rate != 0 && bitrate_kbps != 0
               && effort >= protocol::k_min_encoder_effort
               && effort <= protocol::k_max_encoder_effort;
    }
};

/// What a chip's encoder can produce, and why it refused the rest (for the host log: an
/// encoder that fails on a user's PC must say why without a debugger).
struct EncoderProbe {
    EncoderSupport support;
    std::string notes; ///< Runtime details and refusal reasons, "; "-separated; may be empty.

    void note(std::string_view text) {
        if (!notes.empty()) {
            notes += "; ";
        }
        notes += text;
    }
};

struct EncodedFrame {
    std::vector<std::byte> data; ///< Annex B bitstream for one picture.
    bool keyframe = false;
};

class VideoEncoder {
public:
    VideoEncoder() = default;
    VideoEncoder(const VideoEncoder&) = delete;
    VideoEncoder& operator=(const VideoEncoder&) = delete;
    VideoEncoder(VideoEncoder&&) = delete;
    VideoEncoder& operator=(VideoEncoder&&) = delete;
    virtual ~VideoEncoder() = default;

    /// Encodes the input texture's current contents. `keyframe` forces an IDR picture with
    /// parameter sets (used for the first frame and on request after packet loss).
    [[nodiscard]] virtual Result<EncodedFrame> encode(bool keyframe) = 0;

    [[nodiscard]] virtual const EncoderSettings& settings() const noexcept = 0;

    /// "NVENC", "AMF" or "Quick Sync", for logs.
    [[nodiscard]] virtual std::string_view name() const noexcept = 0;
};

/// "HEVC" or "H.264", for logs.
[[nodiscard]] constexpr std::string_view codec_name(protocol::Codec codec) noexcept {
    return codec == protocol::Codec::Hevc ? "HEVC" : "H.264";
}

} // namespace viewport::host

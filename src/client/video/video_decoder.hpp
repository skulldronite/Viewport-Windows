// Hardware decoding with FFmpeg's D3D11VA path.
//
// FFmpeg parses the bitstream and drives the GPU's DXVA decoder directly (no Media Foundation, so
// Windows 10 LTSC's missing Store HEVC extension does not matter). Pictures are decoded into
// textures on our own device that the renderer can read: no copies. Low-delay, single-threaded
// decoding means every frame comes out as soon as it goes in. Software decoding is refused.

#pragma once

#include <d3d11.h>

#include <cstddef>
#include <memory>
#include <optional>
#include <span>

#include "client/video/video_device.hpp"
#include "common/error.hpp"
#include "protocol/control_messages.hpp"

struct AVBufferRef;
struct AVCodecContext;
struct AVFrame;
struct AVPacket;

namespace viewport::client {

/// A decoded NV12 picture: one slice of a texture array owned by the decoder.
struct DecodedPicture {
    ID3D11Texture2D* texture = nullptr;
    UINT slice = 0;
    int width = 0;
    int height = 0;
};

class VideoDecoder {
public:
    [[nodiscard]] static Result<std::unique_ptr<VideoDecoder>>
    create(protocol::Codec codec, const VideoDevice& device);

    VideoDecoder(const VideoDecoder&) = delete;
    VideoDecoder& operator=(const VideoDecoder&) = delete;
    VideoDecoder(VideoDecoder&&) = delete;
    VideoDecoder& operator=(VideoDecoder&&) = delete;
    ~VideoDecoder();

    /// Decodes one complete frame. The picture stays valid until the next decode().
    /// std::nullopt: the decoder accepted the data but produced no picture yet.
    [[nodiscard]] Result<std::optional<DecodedPicture>> decode(std::span<const std::byte> frame);

private:
    VideoDecoder() = default;

    AVBufferRef* m_device = nullptr;
    AVCodecContext* m_context = nullptr;
    AVPacket* m_packet = nullptr;
    AVFrame* m_frame = nullptr;
};

} // namespace viewport::client

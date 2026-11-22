// Hardware decoding with FFmpeg's D3D11VA path.
//
// FFmpeg parses the bitstream and drives the GPU's DXVA decoder directly (no Media Foundation, so
// Windows 10 LTSC's missing Store HEVC extension does not matter). Pictures are decoded into
// texture-array slices on our own device. Low-delay, single-threaded decoding means every frame
// comes out as soon as it goes in. FFmpeg's own fallback to software decoding is refused: the
// processor decodes only when asked to (DecoderKind::Software, for GPUs on the list in
// decoder_choice.hpp), and then hands back the picture's planes in memory.
//
// decode() returns only once the GPU has finished writing the picture (an event query after the
// decode): an old Intel driver (HD 4000) otherwise let later reads see a reused surface's older
// contents, which showed as text appearing late and changed areas jumping back.

#pragma once

#include <d3d11.h>

#include <wil/com.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>

#include "client/video/decoder_choice.hpp"
#include "client/video/plane_uploader.hpp"
#include "client/video/video_device.hpp"
#include "common/error.hpp"
#include "protocol/control_messages.hpp"

struct AVBufferRef;
struct AVCodec;
struct AVCodecContext;
struct AVFrame;
struct AVPacket;

namespace viewport::client {

/// A decoded picture: from the GPU, an NV12 slice of a texture array owned by the decoder; from
/// the CPU, its 4:2:0 planes in memory owned by the decoder.
struct DecodedPicture {
    ID3D11Texture2D* texture = nullptr; ///< Null for a CPU-decoded picture.
    UINT slice = 0;
    std::optional<CpuPlanes> cpu; ///< Set for a CPU-decoded picture.
    int width = 0;
    int height = 0;
    /// The `frame_number` given to decode() with the data this picture came from; nullopt if the
    /// decoder did not say.
    std::optional<std::int64_t> frame_number;
};

class VideoDecoder {
public:
    /// Longest wait for the GPU to finish one picture before giving up waiting (and logging it).
    static constexpr std::chrono::milliseconds k_gpu_wait_limit{100};

    [[nodiscard]] static Result<std::unique_ptr<VideoDecoder>> create(
        protocol::Codec codec, const VideoDevice& device, DecoderKind kind = DecoderKind::Hardware
    );

    VideoDecoder(const VideoDecoder&) = delete;
    VideoDecoder& operator=(const VideoDecoder&) = delete;
    VideoDecoder(VideoDecoder&&) = delete;
    VideoDecoder& operator=(VideoDecoder&&) = delete;
    ~VideoDecoder();

    /// Decodes one complete frame, tagged `frame_number` (any value; it comes back with the
    /// picture). The picture stays valid until the next decode().
    /// std::nullopt: the decoder accepted the data but produced no picture yet.
    [[nodiscard]] Result<std::optional<DecodedPicture>>
    decode(std::span<const std::byte> frame, std::int64_t frame_number = 0);

private:
    VideoDecoder() = default;

    /// Blocks until the GPU has executed everything submitted so far (up to k_gpu_wait_limit).
    void wait_for_gpu();

    /// Sets `decoder` up to decode on the processor (DecoderKind::Software).
    [[nodiscard]] static Status
    open_software(VideoDecoder& decoder, const AVCodec& codec, bool hevc);

    DecoderKind m_kind = DecoderKind::Hardware;
    AVBufferRef* m_device = nullptr;
    AVCodecContext* m_context = nullptr;
    AVPacket* m_packet = nullptr;
    AVFrame* m_frame = nullptr;
    wil::com_ptr_nothrow<ID3D11DeviceContext> m_gpu_context;
    wil::com_ptr_nothrow<ID3D11Query> m_gpu_done; ///< Event query: the GPU got this far.
};

} // namespace viewport::client

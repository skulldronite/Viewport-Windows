#include "client/video/video_decoder.hpp"

#include <d3d11.h>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/error.h>
#include <libavutil/hwcontext.h>
#include <libavutil/hwcontext_d3d11va.h>
#include <libavutil/log.h>
}

#include <array>
#include <chrono>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <format>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include "client/video/video_device.hpp"
#include "common/error.hpp"
#include "common/log.hpp"
#include "protocol/control_messages.hpp"

// FFmpeg is a C API: its frames and contexts are reached through casts and raw pointers.
// NOLINTBEGIN(cppcoreguidelines-pro-type-reinterpret-cast,cppcoreguidelines-owning-memory)
// NOLINTBEGIN(cppcoreguidelines-pro-bounds-pointer-arithmetic,performance-no-int-to-ptr)

namespace viewport::client {

namespace {

/// Extra pictures beyond FFmpeg's own needs: the one being copied for display, plus one in flight.
constexpr int k_extra_pictures = 2;

[[nodiscard]] Error ffmpeg_error(std::string_view what, int code) {
    std::array<char, AV_ERROR_MAX_STRING_SIZE> text{};
    av_strerror(code, text.data(), text.size());
    return Error{ErrorKind::Internal, std::format("{} failed: {}", what, text.data()), code};
}

/// FFmpeg's log callback: its messages go to Viewport's log (a GUI process has no console).
/// Errors become warnings, because the caller sees and reports every failure itself.
void forward_ffmpeg_log(void* object, int level, const char* format, va_list arguments) {
    if (level > AV_LOG_WARNING) {
        return;
    }
    constexpr int k_line_size = 512; // bytes; FFmpeg truncates longer lines
    std::array<char, k_line_size> line{};
    int prefix = 1;
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg)
    av_log_format_line2(object, level, format, arguments, line.data(), k_line_size, &prefix);
    std::string_view text{line.data()};
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r')) {
        text.remove_suffix(1);
    }
    if (level <= AV_LOG_ERROR) {
        log::warning("FFmpeg: {}", text);
    } else {
        log::debug("FFmpeg: {}", text);
    }
}

void install_ffmpeg_log() {
    static std::once_flag installed;
    std::call_once(installed, [] { av_log_set_callback(&forward_ffmpeg_log); });
}

/// FFmpeg's get_format callback: insist on D3D11 output. The textures stay plain decoder surfaces
/// (the renderer copies each picture out rather than sampling them; see VideoRenderer).
AVPixelFormat choose_hardware_format(AVCodecContext* context, const AVPixelFormat* formats) {
    for (const AVPixelFormat* format = formats; *format != AV_PIX_FMT_NONE; ++format) {
        if (*format != AV_PIX_FMT_D3D11) {
            continue;
        }
        AVBufferRef* frames = nullptr;
        if (avcodec_get_hw_frames_parameters(
                context, context->hw_device_ctx, AV_PIX_FMT_D3D11, &frames
            )
            < 0) {
            break;
        }
        auto* pool = reinterpret_cast<AVHWFramesContext*>(frames->data);
        pool->initial_pool_size += k_extra_pictures;
        if (av_hwframe_ctx_init(frames) < 0) {
            av_buffer_unref(&frames);
            break;
        }
        av_buffer_unref(&context->hw_frames_ctx);
        context->hw_frames_ctx = frames;
        return AV_PIX_FMT_D3D11;
    }
    log::error("hardware decoding is not available for this stream");
    return AV_PIX_FMT_NONE;
}

} // namespace

Status VideoDecoder::open_software(VideoDecoder& decoder, const AVCodec& codec, bool hevc) {
    decoder.m_context = avcodec_alloc_context3(&codec);
    decoder.m_packet = av_packet_alloc();
    decoder.m_frame = av_frame_alloc();
    if (decoder.m_context == nullptr || decoder.m_packet == nullptr || decoder.m_frame == nullptr) {
        return make_unexpected(ErrorKind::Internal, "out of memory creating the decoder");
    }
    // NOLINTNEXTLINE(bugprone-signed-bitwise): FFmpeg's flag fields are int by API
    decoder.m_context->flags |= AV_CODEC_FLAG_LOW_DELAY;
    decoder.m_context->thread_count = 1; // frame threading would add a frame of delay
    if (const int status = avcodec_open2(decoder.m_context, &codec, nullptr); status < 0) {
        return std::unexpected{ffmpeg_error("Opening the decoder", status)};
    }
    log::warning("decoder ready: {} in SOFTWARE (debugging build)", hevc ? "HEVC" : "H.264");
    return {};
}

Result<std::unique_ptr<VideoDecoder>>
VideoDecoder::create(protocol::Codec codec, const VideoDevice& device, DecoderKind kind) {
    install_ffmpeg_log();
    const bool hevc = codec == protocol::Codec::Hevc;
    if ((hevc && !device.decoders.hevc_main) || (!hevc && !device.decoders.h264)) {
        return make_unexpected(
            ErrorKind::Unsupported, "This PC cannot decode the host's video format."
        );
    }
    const AVCodec* decoder = avcodec_find_decoder(hevc ? AV_CODEC_ID_HEVC : AV_CODEC_ID_H264);
    if (decoder == nullptr) {
        return make_unexpected(ErrorKind::Unsupported, "FFmpeg was built without this decoder");
    }

    // Private constructor, so std::make_unique cannot be used.
    std::unique_ptr<VideoDecoder> result{new VideoDecoder{}};
    result->m_kind = kind;
    if (kind == DecoderKind::Software) {
        if (auto opened = open_software(*result, *decoder, hevc); !opened) {
            return std::unexpected{std::move(opened.error())};
        }
        return result;
    }

    // Hand FFmpeg our device so decoded pictures live where the renderer can use them.
    result->m_device = av_hwdevice_ctx_alloc(AV_HWDEVICE_TYPE_D3D11VA);
    if (result->m_device == nullptr) {
        return make_unexpected(ErrorKind::Internal, "out of memory creating the decoder");
    }
    const auto* device_context = reinterpret_cast<const AVHWDeviceContext*>(result->m_device->data);
    auto* d3d = static_cast<AVD3D11VADeviceContext*>(device_context->hwctx);
    d3d->device = device.device.get();
    d3d->device->AddRef(); // FFmpeg releases it when the context is freed
    if (const int status = av_hwdevice_ctx_init(result->m_device); status < 0) {
        return std::unexpected{ffmpeg_error("Initialising D3D11VA", status)};
    }

    result->m_context = avcodec_alloc_context3(decoder);
    result->m_packet = av_packet_alloc();
    result->m_frame = av_frame_alloc();
    if (result->m_context == nullptr || result->m_packet == nullptr || result->m_frame == nullptr) {
        return make_unexpected(ErrorKind::Internal, "out of memory creating the decoder");
    }
    AVCodecContext& context = *result->m_context;
    context.hw_device_ctx = av_buffer_ref(result->m_device);
    context.get_format = &choose_hardware_format;
    // NOLINTNEXTLINE(bugprone-signed-bitwise): FFmpeg's flag fields are int by API
    context.flags |= AV_CODEC_FLAG_LOW_DELAY; // output every frame as soon as it is decoded
    context.thread_count = 1;                 // frame threading would add a frame of delay
    if (const int status = avcodec_open2(&context, decoder, nullptr); status < 0) {
        return std::unexpected{ffmpeg_error("Opening the decoder", status)};
    }

    result->m_gpu_context = device.context;
    D3D11_QUERY_DESC query{};
    query.Query = D3D11_QUERY_EVENT;
    if (const HRESULT created = device.device->CreateQuery(&query, result->m_gpu_done.put());
        FAILED(created)) {
        return std::unexpected{hresult_error("Creating the decode completion query", created)};
    }
    log::info("decoder ready: {} via D3D11VA", hevc ? "HEVC" : "H.264");
    return result;
}

void VideoDecoder::wait_for_gpu() {
    m_gpu_context->End(m_gpu_done.get());
    m_gpu_context->Flush(); // start the work now; GetData below does not flush again
    const auto deadline = std::chrono::steady_clock::now() + k_gpu_wait_limit;
    while (m_gpu_context->GetData(
               m_gpu_done.get(), nullptr, 0, static_cast<UINT>(D3D11_ASYNC_GETDATA_DONOTFLUSH)
           )
           == S_FALSE) {
        if (std::chrono::steady_clock::now() >= deadline) {
            log::warning("the GPU did not finish decoding within {} ms", k_gpu_wait_limit.count());
            return;
        }
        SwitchToThread();
    }
}

VideoDecoder::~VideoDecoder() {
    av_frame_free(&m_frame);
    av_packet_free(&m_packet);
    avcodec_free_context(&m_context);
    av_buffer_unref(&m_device);
}

Result<std::optional<DecodedPicture>>
VideoDecoder::decode(std::span<const std::byte> frame, std::int64_t frame_number) {
    if (frame.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        return make_unexpected(ErrorKind::InvalidArgument, "frame is too large");
    }
    av_frame_unref(m_frame); // releases the previously returned picture
    // AVPacket::data is not const, but FFmpeg never writes to a packet without a buffer.
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-const-cast)
    m_packet->data = reinterpret_cast<std::uint8_t*>(const_cast<std::byte*>(frame.data()));
    m_packet->size = static_cast<int>(frame.size());
    m_packet->pts = frame_number; // comes back on the picture made from this data
    const int sent = avcodec_send_packet(m_context, m_packet);
    m_packet->data = nullptr;
    m_packet->size = 0;
    if (sent < 0) {
        return std::unexpected{ffmpeg_error("Decoding", sent)};
    }

    const int received = avcodec_receive_frame(m_context, m_frame);
    if (received == AVERROR(EAGAIN)) {
        return std::optional<DecodedPicture>{};
    }
    if (received < 0) {
        return std::unexpected{ffmpeg_error("Decoding", received)};
    }
    const std::optional<std::int64_t> number =
        m_frame->pts == AV_NOPTS_VALUE ? std::nullopt : std::optional{m_frame->pts};
    if (m_kind == DecoderKind::Software) {
        if (m_frame->format != AV_PIX_FMT_YUV420P && m_frame->format != AV_PIX_FMT_YUVJ420P) {
            return make_unexpected(ErrorKind::Unsupported, "unexpected software picture format");
        }
        return std::optional{DecodedPicture{
            .texture = nullptr,
            .slice = 0,
            .cpu =
                CpuPlanes{
                    .y = m_frame->data[0],
                    .u = m_frame->data[1],
                    .v = m_frame->data[2],
                    .y_stride = m_frame->linesize[0],
                    .u_stride = m_frame->linesize[1],
                    .v_stride = m_frame->linesize[2],
                },
            .width = m_frame->width,
            .height = m_frame->height,
            .frame_number = number,
        }};
    }
    if (m_frame->format != AV_PIX_FMT_D3D11) {
        return make_unexpected(ErrorKind::Unsupported, "the decoder did not use the GPU");
    }
    wait_for_gpu(); // the picture is complete before anyone reads it
    return std::optional{DecodedPicture{
        .texture = reinterpret_cast<ID3D11Texture2D*>(m_frame->data[0]),
        .slice = static_cast<UINT>(reinterpret_cast<std::intptr_t>(m_frame->data[1])),
        .cpu = std::nullopt,
        .width = m_frame->width,
        .height = m_frame->height,
        .frame_number = number,
    }};
}

} // namespace viewport::client

// NOLINTEND(cppcoreguidelines-pro-bounds-pointer-arithmetic,performance-no-int-to-ptr)
// NOLINTEND(cppcoreguidelines-pro-type-reinterpret-cast,cppcoreguidelines-owning-memory)

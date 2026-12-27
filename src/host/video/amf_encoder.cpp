#include "host/video/amf_encoder.hpp"

#include <windows.h>

#include <d3d11.h>

#include <AMF/components/ColorSpace.h>
#include <AMF/components/VideoEncoderHEVC.h>
#include <AMF/components/VideoEncoderVCE.h>
#include <AMF/core/Factory.h>
#include <AMF/core/Version.h>

#include <wil/com.h>
#include <wil/resource.h>

#include <chrono>
#include <cstddef>
#include <format>
#include <memory>
#include <span>
#include <thread>
#include <utility>
#include <vector>

#include "common/error.hpp"
#include "common/log.hpp"
#include "host/broker/stream_config.hpp"
#include "host/video/gpu_device.hpp"
#include "host/video/video_encoder.hpp"
#include "protocol/control_messages.hpp"

namespace viewport::host {

namespace {

constexpr amf_int64 k_bits_per_kilobit = 1000;
constexpr amf_int64 k_full_vbv = 64; // AMF's "initial VBV fullness": 64 = 100 %
constexpr amf_int64 k_query_timeout_ms = 50;
/// Macroblocks per second H.264 level 4.2 allows, and the level asked for above that.
constexpr std::uint64_t k_level_42_macroblock_rate = 522'240;
constexpr amf_int64 k_h264_level_51 = 51;

[[nodiscard]] bool exceeds_level_42(const EncoderSettings& settings) noexcept {
    constexpr std::uint64_t k_macroblock = 16;
    const std::uint64_t columns = (settings.width + k_macroblock - 1) / k_macroblock;
    const std::uint64_t rows = (settings.height + k_macroblock - 1) / k_macroblock;
    return columns * rows * settings.frame_rate > k_level_42_macroblock_rate;
}
constexpr std::chrono::seconds k_output_deadline{1};

[[nodiscard]] Error amf_error(std::string_view what, AMF_RESULT result) {
    return Error{
        ErrorKind::Internal, std::format("{} failed (AMF error {})", what, static_cast<int>(result))
    };
}

/// amfrt64.dll and its factory. Kept alive by every encoder that uses it.
class AmfRuntime {
public:
    [[nodiscard]] static Result<std::shared_ptr<AmfRuntime>> load() {
        wil::unique_hmodule module{
            LoadLibraryExW(AMF_DLL_NAME, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)
        };
        if (!module) {
            return make_unexpected(
                ErrorKind::Unsupported, "AMD's encoder runtime is not installed"
            );
        }
        // NOLINTBEGIN(cppcoreguidelines-pro-type-reinterpret-cast): GetProcAddress' contract.
        auto* const init =
            reinterpret_cast<AMFInit_Fn>(GetProcAddress(module.get(), AMF_INIT_FUNCTION_NAME));
        // NOLINTEND(cppcoreguidelines-pro-type-reinterpret-cast)
        if (init == nullptr) {
            return make_unexpected(ErrorKind::Unsupported, "AMD's encoder runtime is unusable");
        }
        amf::AMFFactory* factory = nullptr;
        if (const AMF_RESULT result = init(AMF_FULL_VERSION, &factory);
            result != AMF_OK || factory == nullptr) {
            return std::unexpected{amf_error("Starting AMF", result)};
        }
        return std::shared_ptr<AmfRuntime>{new AmfRuntime{std::move(module), factory}};
    }

    [[nodiscard]] amf::AMFFactory& factory() const noexcept { return *m_factory; }

private:
    AmfRuntime(wil::unique_hmodule module, amf::AMFFactory* factory) noexcept
        : m_module{std::move(module)}, m_factory{factory} {}

    wil::unique_hmodule m_module;
    amf::AMFFactory* m_factory; ///< Owned by the runtime DLL.
};

[[nodiscard]] const wchar_t* component_id(protocol::Codec codec) noexcept {
    return codec == protocol::Codec::Hevc ? AMFVideoEncoder_HEVC : AMFVideoEncoderVCE_AVC;
}

/// Sets one property. Required ones fail the encoder; the rest are refinements that older
/// drivers may not know, so a refusal is only logged.
template <typename T>
[[nodiscard]] Status
set(amf::AMFPropertyStorage& target, const wchar_t* name, const T& value, bool required = true) {
    const AMF_RESULT result = target.SetProperty(name, value);
    if (result == AMF_OK) {
        return {};
    }
    if (required) {
        return std::unexpected{amf_error("Configuring the AMD encoder", result)};
    }
    log::debug("AMF property not applied (error {})", static_cast<int>(result));
    return {};
}

[[nodiscard]] Status configure_h264(amf::AMFComponent& encoder, const EncoderSettings& settings) {
    const amf_int64 bitrate = amf_int64{settings.bitrate_kbps} * k_bits_per_kilobit;
    const amf_int64 vbv = vbv_buffer_bits(settings.bitrate_kbps, settings.frame_rate);
    // Usage first: it resets everything else to its defaults.
    for (const auto& step : {
             set(encoder,
                 AMF_VIDEO_ENCODER_USAGE,
                 amf_int64{AMF_VIDEO_ENCODER_USAGE_ULTRA_LOW_LATENCY}),
             set(encoder, AMF_VIDEO_ENCODER_PROFILE, amf_int64{AMF_VIDEO_ENCODER_PROFILE_HIGH}),
             set(encoder,
                 AMF_VIDEO_ENCODER_FRAMESIZE,
                 AMFConstructSize(settings.width, settings.height)),
             set(encoder, AMF_VIDEO_ENCODER_FRAMERATE, AMFConstructRate(settings.frame_rate, 1)),
             set(encoder,
                 AMF_VIDEO_ENCODER_RATE_CONTROL_METHOD,
                 amf_int64{AMF_VIDEO_ENCODER_RATE_CONTROL_METHOD_CBR}),
             set(encoder, AMF_VIDEO_ENCODER_TARGET_BITRATE, bitrate),
             set(encoder, AMF_VIDEO_ENCODER_PEAK_BITRATE, bitrate),
             set(encoder, AMF_VIDEO_ENCODER_VBV_BUFFER_SIZE, vbv),
             set(encoder, AMF_VIDEO_ENCODER_INITIAL_VBV_BUFFER_FULLNESS, k_full_vbv, false),
             set(encoder, AMF_VIDEO_ENCODER_B_PIC_PATTERN, amf_int64{0}, false),
             set(encoder, AMF_VIDEO_ENCODER_IDR_PERIOD, amf_int64{0}, false),
             set(encoder, AMF_VIDEO_ENCODER_QUERY_TIMEOUT, k_query_timeout_ms, false),
             set(encoder,
                 AMF_VIDEO_ENCODER_OUTPUT_COLOR_PROFILE,
                 amf_int64{AMF_VIDEO_CONVERTER_COLOR_PROFILE_709},
                 false),
             set(encoder,
                 AMF_VIDEO_ENCODER_OUTPUT_TRANSFER_CHARACTERISTIC,
                 amf_int64{AMF_COLOR_TRANSFER_CHARACTERISTIC_BT709},
                 false),
             set(encoder,
                 AMF_VIDEO_ENCODER_OUTPUT_COLOR_PRIMARIES,
                 amf_int64{AMF_COLOR_PRIMARIES_BT709},
                 false),
             set(encoder, AMF_VIDEO_ENCODER_FULL_RANGE_COLOR, false, false),
         }) {
        if (!step) {
            return step;
        }
    }
    if (exceeds_level_42(settings)) {
        // Big frames (full colour especially) need a higher level than AMF's default.
        return set(encoder, AMF_VIDEO_ENCODER_PROFILE_LEVEL, k_h264_level_51, false);
    }
    return {};
}

[[nodiscard]] Status configure_hevc(amf::AMFComponent& encoder, const EncoderSettings& settings) {
    const amf_int64 bitrate = amf_int64{settings.bitrate_kbps} * k_bits_per_kilobit;
    const amf_int64 vbv = vbv_buffer_bits(settings.bitrate_kbps, settings.frame_rate);
    for (const auto& step : {
             set(encoder,
                 AMF_VIDEO_ENCODER_HEVC_USAGE,
                 amf_int64{AMF_VIDEO_ENCODER_HEVC_USAGE_ULTRA_LOW_LATENCY}),
             set(encoder,
                 AMF_VIDEO_ENCODER_HEVC_PROFILE,
                 amf_int64{AMF_VIDEO_ENCODER_HEVC_PROFILE_MAIN}),
             set(encoder, AMF_VIDEO_ENCODER_HEVC_TIER, amf_int64{AMF_VIDEO_ENCODER_HEVC_TIER_MAIN}),
             set(encoder,
                 AMF_VIDEO_ENCODER_HEVC_FRAMESIZE,
                 AMFConstructSize(settings.width, settings.height)),
             set(encoder,
                 AMF_VIDEO_ENCODER_HEVC_FRAMERATE,
                 AMFConstructRate(settings.frame_rate, 1)),
             set(encoder,
                 AMF_VIDEO_ENCODER_HEVC_RATE_CONTROL_METHOD,
                 amf_int64{AMF_VIDEO_ENCODER_HEVC_RATE_CONTROL_METHOD_CBR}),
             set(encoder, AMF_VIDEO_ENCODER_HEVC_TARGET_BITRATE, bitrate),
             set(encoder, AMF_VIDEO_ENCODER_HEVC_PEAK_BITRATE, bitrate),
             set(encoder, AMF_VIDEO_ENCODER_HEVC_VBV_BUFFER_SIZE, vbv),
             set(encoder, AMF_VIDEO_ENCODER_HEVC_INITIAL_VBV_BUFFER_FULLNESS, k_full_vbv, false),
             set(encoder, AMF_VIDEO_ENCODER_HEVC_NUM_GOPS_PER_IDR, amf_int64{0}, false),
             set(encoder, AMF_VIDEO_ENCODER_HEVC_GOP_SIZE, amf_int64{0}, false),
             set(encoder,
                 AMF_VIDEO_ENCODER_HEVC_HEADER_INSERTION_MODE,
                 amf_int64{AMF_VIDEO_ENCODER_HEVC_HEADER_INSERTION_MODE_IDR_ALIGNED},
                 false),
             set(encoder, AMF_VIDEO_ENCODER_HEVC_QUERY_TIMEOUT, k_query_timeout_ms, false),
             set(encoder,
                 AMF_VIDEO_ENCODER_HEVC_OUTPUT_COLOR_PROFILE,
                 amf_int64{AMF_VIDEO_CONVERTER_COLOR_PROFILE_709},
                 false),
             set(encoder,
                 AMF_VIDEO_ENCODER_HEVC_OUTPUT_TRANSFER_CHARACTERISTIC,
                 amf_int64{AMF_COLOR_TRANSFER_CHARACTERISTIC_BT709},
                 false),
             set(encoder,
                 AMF_VIDEO_ENCODER_HEVC_OUTPUT_COLOR_PRIMARIES,
                 amf_int64{AMF_COLOR_PRIMARIES_BT709},
                 false),
             set(encoder,
                 AMF_VIDEO_ENCODER_HEVC_NOMINAL_RANGE,
                 amf_int64{AMF_VIDEO_ENCODER_HEVC_NOMINAL_RANGE_STUDIO},
                 false),
         }) {
        if (!step) {
            return step;
        }
    }
    return {};
}

} // namespace

struct AmfEncoder::State {
    std::shared_ptr<AmfRuntime> runtime; ///< First: released last.
    amf::AMFContextPtr context;
    amf::AMFComponentPtr encoder;
    wil::com_ptr_nothrow<ID3D11Texture2D> input;

    State() = default;
    State(const State&) = delete;
    State& operator=(const State&) = delete;
    State(State&&) = delete;
    State& operator=(State&&) = delete;
    ~State() {
        if (encoder) {
            encoder->Terminate();
        }
        if (context) {
            context->Terminate();
        }
    }
};

EncoderProbe AmfEncoder::probe(const GpuDevice& gpu) {
    EncoderProbe probe;
    auto runtime = AmfRuntime::load();
    if (!runtime) {
        probe.note(runtime.error().message());
        return probe;
    }
    amf::AMFContextPtr context;
    AMF_RESULT result = (*runtime)->factory().CreateContext(&context);
    if (result == AMF_OK) {
        result = context->InitDX11(gpu.device.get());
    }
    if (result != AMF_OK) {
        probe.note(amf_error("Opening AMF on this chip", result).message());
        return probe;
    }
    for (const auto codec : {protocol::Codec::H264, protocol::Codec::Hevc}) {
        amf::AMFComponentPtr encoder;
        result = (*runtime)->factory().CreateComponent(context, component_id(codec), &encoder);
        if (result == AMF_OK) {
            (codec == protocol::Codec::Hevc ? probe.support.hevc : probe.support.h264) = true;
            encoder->Terminate();
        } else {
            probe.note(
                std::format(
                    "{} refused (AMF error {})", codec_name(codec), static_cast<int>(result)
                )
            );
        }
    }
    context->Terminate();
    return probe;
}

AmfEncoder::AmfEncoder(const EncoderSettings& settings, std::unique_ptr<State> state) noexcept
    : m_settings{settings}, m_state{std::move(state)} {}

AmfEncoder::~AmfEncoder() = default;

Result<std::unique_ptr<AmfEncoder>>
AmfEncoder::create(const GpuDevice& gpu, const EncoderSettings& settings, ID3D11Texture2D& input) {
    if (!settings.valid()) {
        return make_unexpected(ErrorKind::InvalidArgument, "invalid encoder settings");
    }
    auto state = std::make_unique<State>();
    auto runtime = AmfRuntime::load();
    if (!runtime) {
        return std::unexpected{std::move(runtime.error())};
    }
    state->runtime = std::move(*runtime);
    amf::AMFFactory& factory = state->runtime->factory();
    AMF_RESULT result = factory.CreateContext(&state->context);
    if (result == AMF_OK) {
        result = state->context->InitDX11(gpu.device.get());
    }
    if (result != AMF_OK) {
        return std::unexpected{amf_error("Opening the AMD encoder", result)};
    }
    result = factory.CreateComponent(state->context, component_id(settings.codec), &state->encoder);
    if (result != AMF_OK) {
        return std::unexpected{amf_error("Creating the AMD encoder", result)};
    }
    const Status configured = settings.codec == protocol::Codec::Hevc
                                  ? configure_hevc(*state->encoder, settings)
                                  : configure_h264(*state->encoder, settings);
    if (!configured) {
        return std::unexpected{configured.error()};
    }
    result = state->encoder->Init(amf::AMF_SURFACE_NV12, settings.width, settings.height);
    if (result != AMF_OK) {
        return std::unexpected{amf_error("Starting the AMD encoder", result)};
    }
    state->input = &input;
    log::info(
        "encoder ready: AMF {} {}x{} at {} fps, {} kbps",
        codec_name(settings.codec),
        settings.width,
        settings.height,
        settings.frame_rate,
        settings.bitrate_kbps
    );
    return std::unique_ptr<AmfEncoder>{new AmfEncoder{settings, std::move(state)}};
}

Result<EncodedFrame> AmfEncoder::encode(bool keyframe) {
    const bool hevc = m_settings.codec == protocol::Codec::Hevc;
    amf::AMFSurfacePtr surface;
    AMF_RESULT result =
        m_state->context->CreateSurfaceFromDX11Native(m_state->input.get(), &surface, nullptr);
    if (result != AMF_OK) {
        return std::unexpected{amf_error("Handing the frame to the AMD encoder", result)};
    }
    if (keyframe) {
        if (hevc) {
            (void)surface->SetProperty(
                AMF_VIDEO_ENCODER_HEVC_FORCE_PICTURE_TYPE,
                amf_int64{AMF_VIDEO_ENCODER_HEVC_PICTURE_TYPE_IDR}
            );
            (void)surface->SetProperty(AMF_VIDEO_ENCODER_HEVC_INSERT_HEADER, true);
        } else {
            (void)surface->SetProperty(
                AMF_VIDEO_ENCODER_FORCE_PICTURE_TYPE, amf_int64{AMF_VIDEO_ENCODER_PICTURE_TYPE_IDR}
            );
            (void)surface->SetProperty(AMF_VIDEO_ENCODER_INSERT_SPS, true);
            (void)surface->SetProperty(AMF_VIDEO_ENCODER_INSERT_PPS, true);
        }
    }
    result = m_state->encoder->SubmitInput(surface);
    if (result != AMF_OK) {
        return std::unexpected{amf_error("Encoding a frame", result)};
    }

    // No B-frames and no lookahead: the frame comes out before the next one goes in.
    amf::AMFDataPtr data;
    const auto deadline = std::chrono::steady_clock::now() + k_output_deadline;
    for (;;) {
        result = m_state->encoder->QueryOutput(&data);
        if (result == AMF_OK && data) {
            break;
        }
        if ((result != AMF_OK && result != AMF_REPEAT)
            || std::chrono::steady_clock::now() >= deadline) {
            return std::unexpected{amf_error("Reading the encoded frame", result)};
        }
        std::this_thread::sleep_for(std::chrono::milliseconds{1});
    }
    const amf::AMFBufferPtr buffer{data};
    if (!buffer) {
        return make_unexpected(ErrorKind::Internal, "the AMD encoder returned no bitstream");
    }
    const std::span bytes{static_cast<const std::byte*>(buffer->GetNative()), buffer->GetSize()};
    amf_int64 type = 0;
    (void)buffer->GetProperty(
        hevc ? AMF_VIDEO_ENCODER_HEVC_OUTPUT_DATA_TYPE : AMF_VIDEO_ENCODER_OUTPUT_DATA_TYPE, &type
    );
    const amf_int64 idr = hevc ? amf_int64{AMF_VIDEO_ENCODER_HEVC_OUTPUT_DATA_TYPE_IDR}
                               : amf_int64{AMF_VIDEO_ENCODER_OUTPUT_DATA_TYPE_IDR};
    return EncodedFrame{
        .data = std::vector<std::byte>(bytes.begin(), bytes.end()),
        .keyframe = type == idr,
    };
}

} // namespace viewport::host

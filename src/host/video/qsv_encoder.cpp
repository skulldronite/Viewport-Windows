#include "host/video/qsv_encoder.hpp"

#include <windows.h>

#include <d3d11.h>

#include <vpl/mfx.h>

#include <wil/com.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <format>
#include <memory>
#include <span>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

#include "common/error.hpp"
#include "common/log.hpp"
#include "host/broker/stream_config.hpp"
#include "host/video/gpu_device.hpp"
#include "host/video/video_encoder.hpp"
#include "protocol/control_messages.hpp"

// oneVPL's parameter structures are C unions selected by the codec; reading and writing them is
// the API's contract.
// NOLINTBEGIN(cppcoreguidelines-pro-type-union-access)

namespace viewport::host {

namespace {

constexpr std::uint32_t k_bits_per_kilobit = 1000;
constexpr std::uint32_t k_largest_field = 0xFFFF; // oneVPL rate fields are 16-bit
constexpr mfxU32 k_sync_timeout_ms = 1000;
constexpr int k_busy_retries = 200;
constexpr std::size_t k_surfaces = 2;

[[nodiscard]] Error vpl_error(std::string_view what, mfxStatus status) {
    return Error{
        ErrorKind::Internal,
        std::format("{} failed (Quick Sync error {})", what, static_cast<int>(status))
    };
}

[[nodiscard]] constexpr mfxU16 align_up(std::uint32_t value, std::uint32_t step) noexcept {
    return static_cast<mfxU16>((value + step - 1) / step * step);
}

struct LoaderDeleter {
    void operator()(mfxLoader loader) const noexcept { MFXUnload(loader); }
};
using UniqueLoader = std::unique_ptr<std::remove_pointer_t<mfxLoader>, LoaderDeleter>;

/// A oneVPL session on Intel hardware (whichever runtime the driver installed).
class VplSession {
public:
    [[nodiscard]] static Result<std::unique_ptr<VplSession>> open() {
        UniqueLoader loader{MFXLoad()};
        if (!loader) {
            return make_unexpected(ErrorKind::Unsupported, "Intel's encoder runtime is missing");
        }
        if (!require(loader.get(), "mfxImplDescription.Impl", MFX_IMPL_TYPE_HARDWARE)
            || !require(
                loader.get(), "mfxImplDescription.AccelerationMode", MFX_ACCEL_MODE_VIA_D3D11
            )) {
            return make_unexpected(ErrorKind::Unsupported, "Intel's encoder runtime is unusable");
        }
        mfxSession session = nullptr;
        if (MFXCreateSession(loader.get(), 0, &session) != MFX_ERR_NONE || session == nullptr) {
            return make_unexpected(
                ErrorKind::Unsupported, "No Intel graphics chip with Quick Sync was found"
            );
        }
        return std::unique_ptr<VplSession>{new VplSession{std::move(loader), session}};
    }

    VplSession(const VplSession&) = delete;
    VplSession& operator=(const VplSession&) = delete;
    VplSession(VplSession&&) = delete;
    VplSession& operator=(VplSession&&) = delete;
    ~VplSession() { MFXClose(m_session); }

    [[nodiscard]] mfxSession get() const noexcept { return m_session; }

private:
    VplSession(UniqueLoader loader, mfxSession session) noexcept
        : m_loader{std::move(loader)}, m_session{session} {}

    [[nodiscard]] static bool require(mfxLoader loader, const char* property, mfxU32 value) {
        auto* const config = MFXCreateConfig(loader);
        mfxVariant variant{};
        variant.Type = MFX_VARIANT_TYPE_U32;
        variant.Data.U32 = value;
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): oneVPL names are bytes.
        const auto* const name = reinterpret_cast<const mfxU8*>(property);
        return config != nullptr
               && MFXSetConfigFilterProperty(config, name, variant) == MFX_ERR_NONE;
    }

    UniqueLoader m_loader; ///< Outlives the session (declared first, destroyed last).
    mfxSession m_session;
};

/// Encoder parameters plus the extension buffers they point to (so: not copyable).
struct Parameters {
    mfxVideoParam video{};
    mfxExtVideoSignalInfo signal{};
    mfxExtCodingOption option{};
    std::array<mfxExtBuffer*, 2> extensions{};

    explicit Parameters(const EncoderSettings& settings) {
        const bool hevc = settings.codec == protocol::Codec::Hevc;
        mfxInfoMFX& mfx = video.mfx;
        mfx.CodecId = static_cast<mfxU32>(hevc ? MFX_CODEC_HEVC : MFX_CODEC_AVC);
        mfx.CodecProfile = static_cast<mfxU16>(hevc ? MFX_PROFILE_HEVC_MAIN : MFX_PROFILE_AVC_HIGH);
        mfx.TargetUsage = static_cast<mfxU16>(MFX_TARGETUSAGE_BALANCED);
        mfx.RateControlMethod = static_cast<mfxU16>(MFX_RATECONTROL_CBR);
        mfx.GopPicSize = 0;  // unlimited: keyframes only when asked for
        mfx.GopRefDist = 1;  // I and P frames only
        mfx.IdrInterval = 0; // every I frame is an IDR
        mfx.NumRefFrame = 1;

        // Rates in kbps and buffer sizes in KB are 16-bit fields scaled by a shared multiplier.
        const std::uint32_t buffer_kb =
            vbv_buffer_bits(settings.bitrate_kbps, settings.frame_rate) / (8 * k_bits_per_kilobit);
        const std::uint32_t largest = std::max(settings.bitrate_kbps, buffer_kb);
        const std::uint32_t multiplier = (largest + k_largest_field - 1) / k_largest_field;
        mfx.BRCParamMultiplier = static_cast<mfxU16>(multiplier);
        mfx.TargetKbps = static_cast<mfxU16>(settings.bitrate_kbps / multiplier);
        mfx.MaxKbps = mfx.TargetKbps;
        mfx.BufferSizeInKB =
            static_cast<mfxU16>(std::max<std::uint32_t>(buffer_kb / multiplier, 1));
        mfx.InitialDelayInKB = mfx.BufferSizeInKB;

        mfxFrameInfo& frame = mfx.FrameInfo;
        const std::uint32_t alignment = hevc ? 32 : 16;
        frame.FourCC = static_cast<mfxU32>(MFX_FOURCC_NV12);
        frame.ChromaFormat = static_cast<mfxU16>(MFX_CHROMAFORMAT_YUV420);
        frame.PicStruct = static_cast<mfxU16>(MFX_PICSTRUCT_PROGRESSIVE);
        frame.Width = align_up(settings.width, alignment);
        frame.Height = align_up(settings.height, alignment);
        frame.CropW = settings.width;
        frame.CropH = settings.height;
        frame.FrameRateExtN = settings.frame_rate;
        frame.FrameRateExtD = 1;

        video.AsyncDepth = 1; // one frame in flight: nothing waits in a queue
        video.IOPattern = static_cast<mfxU16>(MFX_IOPATTERN_IN_SYSTEM_MEMORY);

        // BT.709, limited range: what Nv12Converter produces.
        signal.Header.BufferId = static_cast<mfxU32>(MFX_EXTBUFF_VIDEO_SIGNAL_INFO);
        signal.Header.BufferSz = sizeof(signal);
        signal.VideoFormat = 5; // unspecified
        signal.VideoFullRange = 0;
        signal.ColourDescriptionPresent = 1;
        signal.ColourPrimaries = 1; // BT.709
        signal.TransferCharacteristics = 1;
        signal.MatrixCoefficients = 1;
        extensions.at(0) = &signal.Header;
        video.NumExtParam = 1;
        if (!hevc) {
            option.Header.BufferId = static_cast<mfxU32>(MFX_EXTBUFF_CODING_OPTION);
            option.Header.BufferSz = sizeof(option);
            option.MaxDecFrameBuffering = 1; // the decoder may show each frame at once
            extensions.at(1) = &option.Header;
            video.NumExtParam = 2;
        }
        video.ExtParam = extensions.data();
    }

    Parameters(const Parameters&) = delete;
    Parameters& operator=(const Parameters&) = delete;
    Parameters(Parameters&&) = delete;
    Parameters& operator=(Parameters&&) = delete;
    ~Parameters() = default;
};

/// Whether the runtime accepts `settings` (MFX_WRN_* means: with small adjustments).
[[nodiscard]] bool accepts(mfxSession session, const EncoderSettings& settings) {
    Parameters wanted{settings};
    mfxVideoParam answer{};
    answer.mfx.CodecId = wanted.video.mfx.CodecId;
    return MFXVideoENCODE_Query(session, &wanted.video, &answer) >= MFX_ERR_NONE;
}

} // namespace

struct QsvEncoder::State {
    std::unique_ptr<VplSession> session;
    bool initialised = false;
    wil::com_ptr_nothrow<ID3D11DeviceContext> context;
    wil::com_ptr_nothrow<ID3D11Texture2D> input;
    wil::com_ptr_nothrow<ID3D11Texture2D> staging; ///< CPU-readable copy of the input.
    std::size_t pitch = 0;
    std::size_t plane_height = 0; ///< Aligned luma height.
    std::array<std::vector<std::byte>, k_surfaces> memory;
    /// The runtime may keep a surface (by address) until it is done with it: never moved.
    std::array<mfxFrameSurface1, k_surfaces> surfaces{};
    std::size_t current = 0; ///< The surface holding the frame to encode.
    std::vector<std::byte> output;
    mfxBitstream bitstream{};

    State() = default;
    State(const State&) = delete;
    State& operator=(const State&) = delete;
    State(State&&) = delete;
    State& operator=(State&&) = delete;
    ~State() {
        if (initialised) {
            MFXVideoENCODE_Close(session->get());
        }
    }
};

EncoderSupport QsvEncoder::probe() {
    const auto session = VplSession::open();
    if (!session) {
        return {};
    }
    constexpr EncoderSettings k_typical{
        .codec = protocol::Codec::H264,
        .width = 1920,
        .height = 1080,
        .frame_rate = 60,
        .bitrate_kbps = 20'000,
    };
    EncoderSettings hevc = k_typical;
    hevc.codec = protocol::Codec::Hevc;
    return EncoderSupport{
        .h264 = accepts((*session)->get(), k_typical),
        .hevc = accepts((*session)->get(), hevc),
    };
}

QsvEncoder::QsvEncoder(const EncoderSettings& settings, std::unique_ptr<State> state) noexcept
    : m_settings{settings}, m_state{std::move(state)} {}

QsvEncoder::~QsvEncoder() = default;

Result<std::unique_ptr<QsvEncoder>>
QsvEncoder::create(const GpuDevice& gpu, const EncoderSettings& settings, ID3D11Texture2D& input) {
    if (!settings.valid()) {
        return make_unexpected(ErrorKind::InvalidArgument, "invalid encoder settings");
    }
    auto state = std::make_unique<State>();
    auto session = VplSession::open();
    if (!session) {
        return std::unexpected{std::move(session.error())};
    }
    state->session = std::move(*session);
    Parameters parameters{settings};
    mfxStatus status = MFXVideoENCODE_Init(state->session->get(), &parameters.video);
    if (status < MFX_ERR_NONE) {
        return std::unexpected{vpl_error("Starting the Intel encoder", status)};
    }
    state->initialised = true;

    // The buffer size the runtime settled on bounds one encoded frame.
    mfxVideoParam actual{};
    status = MFXVideoENCODE_GetVideoParam(state->session->get(), &actual);
    const std::size_t frame_bytes = std::size_t{settings.width} * settings.height * 3 / 2;
    const std::size_t buffer_bytes = status >= MFX_ERR_NONE
                                         ? std::size_t{actual.mfx.BufferSizeInKB} * 1000
                                               * std::max<mfxU16>(actual.mfx.BRCParamMultiplier, 1)
                                         : 0;
    state->output.resize(std::max(buffer_bytes, frame_bytes));
    state->bitstream.Data = reinterpret_cast<mfxU8*>(state->output.data()); // NOLINT
    state->bitstream.MaxLength = static_cast<mfxU32>(state->output.size());

    const mfxFrameInfo& frame = parameters.video.mfx.FrameInfo;
    state->pitch = frame.Width;
    state->plane_height = frame.Height;
    for (std::size_t index = 0; index < k_surfaces; ++index) {
        auto& memory = state->memory.at(index);
        memory.resize(state->pitch * state->plane_height * 3 / 2);
        auto& surface = state->surfaces.at(index);
        surface.Info = frame;
        surface.Data.Pitch = static_cast<mfxU16>(state->pitch);
        // NOLINTBEGIN(cppcoreguidelines-pro-type-reinterpret-cast): oneVPL takes byte pointers.
        surface.Data.Y = reinterpret_cast<mfxU8*>(memory.data());
        surface.Data.UV = reinterpret_cast<mfxU8*>(
            std::span{memory}.subspan(state->pitch * state->plane_height).data()
        );
        // NOLINTEND(cppcoreguidelines-pro-type-reinterpret-cast)
    }

    D3D11_TEXTURE2D_DESC description{};
    input.GetDesc(&description);
    description.Usage = D3D11_USAGE_STAGING;
    description.BindFlags = 0;
    description.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    description.MiscFlags = 0;
    if (const HRESULT result =
            gpu.device->CreateTexture2D(&description, nullptr, state->staging.put());
        FAILED(result)) {
        return std::unexpected{hresult_error("Creating the Intel encoder's input copy", result)};
    }
    state->context = gpu.context;
    state->input = &input;
    log::info(
        "encoder ready: Quick Sync {} {}x{} at {} fps, {} kbps",
        codec_name(settings.codec),
        settings.width,
        settings.height,
        settings.frame_rate,
        settings.bitrate_kbps
    );
    return std::unique_ptr<QsvEncoder>{new QsvEncoder{settings, std::move(state)}};
}

Status QsvEncoder::upload() {
    State& state = *m_state;
    state.context->CopyResource(state.staging.get(), state.input.get());
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (const HRESULT result =
            state.context->Map(state.staging.get(), 0, D3D11_MAP_READ, 0, &mapped);
        FAILED(result)) {
        return std::unexpected{hresult_error("Reading the frame for the Intel encoder", result)};
    }
    const std::size_t width = m_settings.width;
    const std::size_t height = m_settings.height;
    const std::span source{
        static_cast<const std::byte*>(mapped.pData), std::size_t{mapped.RowPitch} * height * 3 / 2
    };
    const auto free_surface = std::ranges::find_if(state.surfaces, [](const mfxFrameSurface1& s) {
        return s.Data.Locked == 0;
    });
    const auto index = static_cast<std::size_t>(free_surface - state.surfaces.begin());
    if (index >= k_surfaces) {
        state.context->Unmap(state.staging.get(), 0);
        return make_unexpected(ErrorKind::Internal, "the Intel encoder holds every input frame");
    }
    const std::span target{state.memory.at(index)};
    const std::size_t chroma_source = std::size_t{mapped.RowPitch} * height;
    const std::size_t chroma_target = state.pitch * state.plane_height;
    for (std::size_t row = 0; row < height; ++row) {
        std::ranges::copy(
            source.subspan(row * mapped.RowPitch, width), target.subspan(row * state.pitch).begin()
        );
    }
    for (std::size_t row = 0; row < height / 2; ++row) {
        std::ranges::copy(
            source.subspan(chroma_source + (row * mapped.RowPitch), width),
            target.subspan(chroma_target + (row * state.pitch)).begin()
        );
    }
    state.context->Unmap(state.staging.get(), 0);
    state.current = index;
    return {};
}

Result<EncodedFrame> QsvEncoder::encode(bool keyframe) {
    if (auto uploaded = upload(); !uploaded) {
        return std::unexpected{std::move(uploaded.error())};
    }
    State& state = *m_state;
    mfxEncodeCtrl control{};
    control.FrameType = static_cast<mfxU16>(
        static_cast<unsigned>(MFX_FRAMETYPE_I) | static_cast<unsigned>(MFX_FRAMETYPE_REF)
        | static_cast<unsigned>(MFX_FRAMETYPE_IDR)
    );
    mfxSyncPoint sync = nullptr;
    mfxStatus status = MFX_ERR_NONE;
    for (int attempt = 0; attempt < k_busy_retries; ++attempt) {
        status = MFXVideoENCODE_EncodeFrameAsync(
            state.session->get(),
            keyframe ? &control : nullptr,
            &state.surfaces.at(state.current),
            &state.bitstream,
            &sync
        );
        if (status != MFX_WRN_DEVICE_BUSY) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds{1});
    }
    if (status < MFX_ERR_NONE || sync == nullptr) {
        return std::unexpected{vpl_error("Encoding a frame", status)};
    }
    status = MFXVideoCORE_SyncOperation(state.session->get(), sync, k_sync_timeout_ms);
    if (status < MFX_ERR_NONE) {
        return std::unexpected{vpl_error("Waiting for the encoded frame", status)};
    }
    const std::span bytes =
        std::span{state.output}.subspan(state.bitstream.DataOffset, state.bitstream.DataLength);
    EncodedFrame encoded{
        .data = std::vector<std::byte>(bytes.begin(), bytes.end()),
        .keyframe = (state.bitstream.FrameType & static_cast<unsigned>(MFX_FRAMETYPE_IDR)) != 0,
    };
    state.bitstream.DataOffset = 0;
    state.bitstream.DataLength = 0;
    return encoded;
}

} // namespace viewport::host

// NOLINTEND(cppcoreguidelines-pro-type-union-access)

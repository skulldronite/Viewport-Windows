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
#include <utility>
#include <vector>

#include "common/error.hpp"
#include "common/log.hpp"
#include "host/broker/stream_config.hpp"
#include "host/video/gpu_device.hpp"
#include "host/video/qsv_session.hpp"
#include "host/video/video_encoder.hpp"
#include "protocol/control_messages.hpp"

// oneVPL's parameter structures are C unions selected by the codec; reading and writing them is
// the API's contract.
// NOLINTBEGIN(cppcoreguidelines-pro-type-union-access)

namespace viewport::host {

namespace {

constexpr mfxU32 k_sync_timeout_ms = 1000;
constexpr int k_busy_retries = 200;
constexpr std::size_t k_surfaces = 2;

[[nodiscard]] Error vpl_error(std::string_view what, mfxStatus status) {
    return Error{ErrorKind::Internal, std::format("{} failed ({})", what, describe_status(status))};
}

/// The runtime's verdict on `settings`: MFX_ERR_NONE or MFX_WRN_* (accepted, perhaps with small
/// adjustments), or the error that refuses them. The answer must carry the same extension
/// buffers as the question; the Media SDK runtimes of older chips refuse anything else.
[[nodiscard]] mfxStatus query(mfxSession session, const EncoderSettings& settings) {
    QsvParameters wanted{settings};
    QsvParameters answer{settings};
    return MFXVideoENCODE_Query(session, &wanted.video, &answer.video);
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

EncoderProbe QsvEncoder::probe(const GpuDevice& gpu) {
    EncoderProbe probe;
    const auto session = VplSession::open();
    if (!session) {
        probe.note(session.error().message());
        return probe;
    }
    probe.note((*session)->runtime_description());
    for (const auto codec : {protocol::Codec::H264, protocol::Codec::Hevc}) {
        if (codec == protocol::Codec::Hevc && !streams_hevc_well(gpu.device_id)) {
            probe.note("HEVC skipped (this chip's HEVC is too slow for 60 fps; H.264 is quick)");
            continue;
        }
        const EncoderSettings typical{
            .codec = codec,
            .width = 1920,
            .height = 1080,
            .frame_rate = 60,
            .bitrate_kbps = 20'000,
        };
        const mfxStatus status = query((*session)->get(), typical);
        // Partial acceleration would mean encoding on the processor: far too slow to stream.
        if (status >= MFX_ERR_NONE && status != MFX_WRN_PARTIAL_ACCELERATION) {
            (codec == protocol::Codec::Hevc ? probe.support.hevc : probe.support.h264) = true;
        } else {
            probe.note(std::format("{} refused ({})", codec_name(codec), describe_status(status)));
        }
    }
    return probe;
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
    QsvParameters parameters{settings};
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

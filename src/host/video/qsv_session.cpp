#include "host/video/qsv_session.hpp"

#include <vpl/mfx.h>

#include <algorithm>
#include <cstdint>
#include <format>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include "common/error.hpp"
#include "host/video/encoder_effort.hpp"
#include "host/video/video_encoder.hpp"
#include "protocol/control_messages.hpp"

// oneVPL's parameter structures are C unions selected by the codec; filling them is the API's
// contract.
// NOLINTBEGIN(cppcoreguidelines-pro-type-union-access)

namespace viewport::host {

namespace {

constexpr std::uint32_t k_bits_per_kilobit = 1000;
constexpr std::uint32_t k_largest_field = 0xFFFF; // oneVPL's rate and GOP fields are 16-bit

[[nodiscard]] constexpr mfxU16 align_up(std::uint32_t value, std::uint32_t step) noexcept {
    return static_cast<mfxU16>((value + step - 1) / step * step);
}

[[nodiscard]] constexpr std::string_view status_name(mfxStatus status) noexcept {
    switch (status) {
        case MFX_ERR_NONE:
            return "no error";
        case MFX_ERR_UNKNOWN:
            return "unknown error";
        case MFX_ERR_NULL_PTR:
            return "null pointer";
        case MFX_ERR_UNSUPPORTED:
            return "unsupported";
        case MFX_ERR_MEMORY_ALLOC:
            return "out of memory";
        case MFX_ERR_NOT_INITIALIZED:
            return "not initialised";
        case MFX_ERR_NOT_FOUND:
            return "not found";
        case MFX_ERR_DEVICE_LOST:
            return "device lost";
        case MFX_ERR_INCOMPATIBLE_VIDEO_PARAM:
            return "incompatible video parameters";
        case MFX_ERR_INVALID_VIDEO_PARAM:
            return "invalid video parameters";
        case MFX_ERR_UNDEFINED_BEHAVIOR:
            return "undefined behaviour";
        case MFX_ERR_DEVICE_FAILED:
            return "device failed";
        case MFX_ERR_NOT_IMPLEMENTED:
            return "not implemented";
        case MFX_WRN_PARTIAL_ACCELERATION:
            return "software only";
        case MFX_WRN_INCOMPATIBLE_VIDEO_PARAM:
            return "adjusted video parameters";
        default:
            return "";
    }
}

} // namespace

std::string describe_status(mfxStatus status) {
    const std::string_view name = status_name(status);
    return name.empty() ? std::format("Quick Sync status {}", static_cast<int>(status))
                        : std::format("Quick Sync status {}: {}", static_cast<int>(status), name);
}

Result<std::unique_ptr<VplSession>> VplSession::open() {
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
    if (const mfxStatus status = MFXCreateSession(loader.get(), 0, &session);
        status != MFX_ERR_NONE || session == nullptr) {
        return make_unexpected(
            ErrorKind::Unsupported,
            std::format(
                "No Intel graphics chip with a Quick Sync runtime was found ({})",
                describe_status(status)
            )
        );
    }
    return std::unique_ptr<VplSession>{new VplSession{std::move(loader), session}};
}

std::string VplSession::runtime_description() const {
    mfxVersion version{};
    if (MFXQueryVersion(m_session, &version) != MFX_ERR_NONE) {
        return "Quick Sync runtime of unknown version";
    }
    // API 1.x runtimes are the Media SDK of chips up to 11th generation; 2.x is oneVPL.
    return std::format(
        "Quick Sync runtime: {}, API {}.{}",
        version.Major < 2 ? "Media SDK" : "oneVPL",
        version.Major,
        version.Minor
    );
}

bool VplSession::require(mfxLoader loader, const char* property, mfxU32 value) {
    auto* const config = MFXCreateConfig(loader);
    mfxVariant variant{};
    variant.Type = MFX_VARIANT_TYPE_U32;
    variant.Data.U32 = value;
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): oneVPL names are bytes.
    const auto* const name = reinterpret_cast<const mfxU8*>(property);
    return config != nullptr && MFXSetConfigFilterProperty(config, name, variant) == MFX_ERR_NONE;
}

QsvParameters::QsvParameters(const EncoderSettings& settings) {
    const bool hevc = settings.codec == protocol::Codec::Hevc;
    mfxInfoMFX& mfx = video.mfx;
    mfx.CodecId = static_cast<mfxU32>(hevc ? MFX_CODEC_HEVC : MFX_CODEC_AVC);
    mfx.CodecProfile = static_cast<mfxU16>(hevc ? MFX_PROFILE_HEVC_MAIN : MFX_PROFILE_AVC_HIGH);
    mfx.TargetUsage = static_cast<mfxU16>(qsv_target_usage(settings.effort));
    mfx.RateControlMethod = static_cast<mfxU16>(MFX_RATECONTROL_CBR);
    // Keyframes only when asked for. 0 would mean "the runtime's default", which the Media SDK
    // of older chips takes as a keyframe every 256 frames: the longest GOP it allows instead.
    mfx.GopPicSize = static_cast<mfxU16>(k_largest_field);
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
    mfx.BufferSizeInKB = static_cast<mfxU16>(std::max<std::uint32_t>(buffer_kb / multiplier, 1));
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
        // Without HRD conformance, CBR stops padding every frame with filler up to the
        // per-frame budget (an unchanged desktop then costs almost nothing).
        option.NalHrdConformance = static_cast<mfxU16>(MFX_CODINGOPTION_OFF);
        option.VuiNalHrdParameters = static_cast<mfxU16>(MFX_CODINGOPTION_OFF);
        extensions.at(1) = &option.Header;
        video.NumExtParam = 2;
    }
    video.ExtParam = extensions.data();
}

} // namespace viewport::host

// NOLINTEND(cppcoreguidelines-pro-type-union-access)

#include "host/video/nvenc_encoder.hpp"

#include <array>
#include <d3d11.h>

#include <ffnvcodec/nvEncodeAPI.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <memory>
#include <span>
#include <utility>
#include <vector>

#include "common/error.hpp"
#include "common/log.hpp"
#include "host/broker/stream_config.hpp"
#include "host/video/gpu_device.hpp"
#include "host/video/nvenc_library.hpp"
#include "host/video/video_encoder.hpp"
#include "protocol/control_messages.hpp"

namespace viewport::host {

namespace {

constexpr std::uint32_t k_bits_per_kilobit = 1000;

/// NVIDIA's preset for an encoder effort: P1 (fastest) to P7 (best).
[[nodiscard]] GUID preset_guid(std::uint8_t effort) noexcept {
    const std::array presets{
        NV_ENC_PRESET_P1_GUID,
        NV_ENC_PRESET_P2_GUID,
        NV_ENC_PRESET_P3_GUID,
        NV_ENC_PRESET_P4_GUID,
        NV_ENC_PRESET_P5_GUID,
        NV_ENC_PRESET_P6_GUID,
        NV_ENC_PRESET_P7_GUID,
    };
    static_assert(presets.size() == protocol::k_max_encoder_effort);
    // EncoderSettings::valid() keeps the effort in range.
    return presets.at(effort - protocol::k_min_encoder_effort);
}

[[nodiscard]] GUID codec_guid(protocol::Codec codec) noexcept {
    return codec == protocol::Codec::Hevc ? NV_ENC_CODEC_HEVC_GUID : NV_ENC_CODEC_H264_GUID;
}

/// BT.709, limited range: what Nv12Converter produces.
template <typename Vui>
void describe_colour(Vui& vui) noexcept {
    vui.videoSignalTypePresentFlag = 1;
    vui.videoFullRangeFlag = 0;
    vui.colourDescriptionPresentFlag = 1;
    vui.colourPrimaries = NV_ENC_VUI_COLOR_PRIMARIES_BT709;
    vui.transferCharacteristics = NV_ENC_VUI_TRANSFER_CHARACTERISTIC_BT709;
    vui.colourMatrix = NV_ENC_VUI_MATRIX_COEFFS_BT709;
}

/// Applies the low-latency settings on top of NVIDIA's ultra-low-latency preset.
void configure(NV_ENC_CONFIG& config, const EncoderSettings& settings) noexcept {
    const std::uint32_t bitrate = settings.bitrate_kbps * k_bits_per_kilobit;
    config.gopLength = NVENC_INFINITE_GOPLENGTH;
    config.frameIntervalP = 1; // I and P frames only: no B-frames, no reordering delay

    NV_ENC_RC_PARAMS& rate = config.rcParams;
    rate.rateControlMode = NV_ENC_PARAMS_RC_CBR;
    rate.averageBitRate = bitrate;
    rate.maxBitRate = bitrate;
    // A few frames' worth of bits, so a big change fits into one complete frame (see header).
    rate.vbvBufferSize = vbv_buffer_bits(settings.bitrate_kbps, settings.frame_rate);
    rate.vbvInitialDelay = rate.vbvBufferSize;
    rate.enableLookahead = 0;
    rate.zeroReorderDelay = 1;

    // NVENC's per-codec settings live in a C union selected by the codec GUID.
    // NOLINTBEGIN(cppcoreguidelines-pro-type-union-access)
    if (settings.codec == protocol::Codec::Hevc) {
        config.profileGUID = NV_ENC_HEVC_PROFILE_MAIN_GUID;
        NV_ENC_CONFIG_HEVC& hevc = config.encodeCodecConfig.hevcConfig;
        hevc.idrPeriod = NVENC_INFINITE_GOPLENGTH;
        hevc.repeatSPSPPS = 1;
        hevc.chromaFormatIDC = 1; // 4:2:0
        hevc.inputBitDepth = NV_ENC_BIT_DEPTH_8;
        hevc.outputBitDepth = NV_ENC_BIT_DEPTH_8; // Main profile: what the laptop decodes
        describe_colour(hevc.hevcVUIParameters);
    } else {
        config.profileGUID = NV_ENC_H264_PROFILE_HIGH_GUID;
        NV_ENC_CONFIG_H264& h264 = config.encodeCodecConfig.h264Config;
        h264.idrPeriod = NVENC_INFINITE_GOPLENGTH;
        h264.repeatSPSPPS = 1;
        h264.chromaFormatIDC = 1;
        h264.inputBitDepth = NV_ENC_BIT_DEPTH_8;
        h264.outputBitDepth = NV_ENC_BIT_DEPTH_8;
        describe_colour(h264.h264VUIParameters);
    }
    // NOLINTEND(cppcoreguidelines-pro-type-union-access)
}

} // namespace

// NVENC's API contract is that every parameter struct starts zero-initialised (the SDK samples
// memset them) and only the relevant fields are set; some of its enums have no zero value.
// NOLINTBEGIN(bugprone-invalid-enum-default-initialization)

NvencEncoder::NvencEncoder(
    std::shared_ptr<const NvencLibrary> library, const EncoderSettings& settings
)
    : m_library{std::move(library)}, m_settings{settings} {}

EncoderProbe NvencEncoder::probe(const NvencLibrary& library, const GpuDevice& gpu) {
    const auto& api = library.api();
    NV_ENC_OPEN_ENCODE_SESSION_EX_PARAMS params{};
    params.version = NV_ENC_OPEN_ENCODE_SESSION_EX_PARAMS_VER;
    params.deviceType = NV_ENC_DEVICE_TYPE_DIRECTX;
    params.device = gpu.device.get();
    params.apiVersion = NVENCAPI_VERSION;
    void* session = nullptr;
    EncoderProbe probe;
    if (const NVENCSTATUS status = api.nvEncOpenEncodeSessionEx(&params, &session);
        status != NV_ENC_SUCCESS) {
        probe.note(
            std::format("NVENC session refused (NVENC status {})", static_cast<int>(status))
        );
        return probe;
    }
    std::uint32_t count = 0;
    if (api.nvEncGetEncodeGUIDCount(session, &count) == NV_ENC_SUCCESS && count > 0) {
        std::vector<GUID> codecs(count);
        std::uint32_t listed = 0;
        if (api.nvEncGetEncodeGUIDs(session, codecs.data(), count, &listed) == NV_ENC_SUCCESS) {
            EncoderSupport& support = probe.support;
            for (const GUID& codec : std::span{codecs}.first(std::min(listed, count))) {
                support.h264 = support.h264 || codec == NV_ENC_CODEC_H264_GUID;
                support.hevc = support.hevc || codec == NV_ENC_CODEC_HEVC_GUID;
            }
        }
    }
    api.nvEncDestroyEncoder(session);
    return probe;
}

Result<std::unique_ptr<NvencEncoder>> NvencEncoder::create(
    std::shared_ptr<const NvencLibrary> library,
    const GpuDevice& gpu,
    const EncoderSettings& settings,
    ID3D11Texture2D& input
) {
    if (!settings.valid()) {
        return make_unexpected(ErrorKind::InvalidArgument, "invalid encoder settings");
    }
    // Private constructor, so std::make_unique cannot be used.
    std::unique_ptr<NvencEncoder> encoder{new NvencEncoder{std::move(library), settings}};
    if (auto status = encoder->open(gpu); !status) {
        return std::unexpected{std::move(status.error())};
    }
    if (auto status = encoder->initialise(); !status) {
        return std::unexpected{std::move(status.error())};
    }
    if (auto status = encoder->register_input(input); !status) {
        return std::unexpected{std::move(status.error())};
    }
    log::info(
        "encoder ready: NVENC {} {}x{} at {} fps, {} kbps",
        codec_name(settings.codec),
        settings.width,
        settings.height,
        settings.frame_rate,
        settings.bitrate_kbps
    );
    return encoder;
}

NvencEncoder::~NvencEncoder() {
    const auto& api = m_library->api();
    if (m_input != nullptr) {
        api.nvEncUnregisterResource(m_session, m_input);
    }
    if (m_bitstream != nullptr) {
        api.nvEncDestroyBitstreamBuffer(m_session, m_bitstream);
    }
    if (m_session != nullptr) {
        api.nvEncDestroyEncoder(m_session);
    }
}

Status NvencEncoder::open(const GpuDevice& gpu) {
    NV_ENC_OPEN_ENCODE_SESSION_EX_PARAMS params{};
    params.version = NV_ENC_OPEN_ENCODE_SESSION_EX_PARAMS_VER;
    params.deviceType = NV_ENC_DEVICE_TYPE_DIRECTX;
    params.device = gpu.device.get();
    params.apiVersion = NVENCAPI_VERSION;
    const NVENCSTATUS status = m_library->api().nvEncOpenEncodeSessionEx(&params, &m_session);
    if (status != NV_ENC_SUCCESS) {
        m_session = nullptr;
        return std::unexpected{m_library->error("Opening the NVENC session", status, nullptr)};
    }
    return {};
}

Status NvencEncoder::initialise() {
    const auto& api = m_library->api();
    const GUID codec = codec_guid(m_settings.codec);

    NV_ENC_PRESET_CONFIG preset{};
    preset.version = NV_ENC_PRESET_CONFIG_VER;
    preset.presetCfg.version = NV_ENC_CONFIG_VER;
    NVENCSTATUS status = api.nvEncGetEncodePresetConfigEx(
        m_session,
        codec,
        preset_guid(m_settings.effort),
        NV_ENC_TUNING_INFO_ULTRA_LOW_LATENCY,
        &preset
    );
    if (status != NV_ENC_SUCCESS) {
        return std::unexpected{m_library->error("Reading the encoder preset", status, m_session)};
    }
    NV_ENC_CONFIG config = preset.presetCfg;
    config.version = NV_ENC_CONFIG_VER;
    configure(config, m_settings);

    NV_ENC_INITIALIZE_PARAMS init{};
    init.version = NV_ENC_INITIALIZE_PARAMS_VER;
    init.encodeGUID = codec;
    init.presetGUID = preset_guid(m_settings.effort);
    init.tuningInfo = NV_ENC_TUNING_INFO_ULTRA_LOW_LATENCY;
    init.encodeWidth = m_settings.width;
    init.encodeHeight = m_settings.height;
    init.darWidth = m_settings.width;
    init.darHeight = m_settings.height;
    init.maxEncodeWidth = m_settings.width;
    init.maxEncodeHeight = m_settings.height;
    init.frameRateNum = m_settings.frame_rate;
    init.frameRateDen = 1;
    init.enablePTD = 1;
    init.enableEncodeAsync = 0;
    init.bufferFormat = NV_ENC_BUFFER_FORMAT_NV12;
    init.encodeConfig = &config;
    status = api.nvEncInitializeEncoder(m_session, &init);
    if (status != NV_ENC_SUCCESS) {
        return std::unexpected{m_library->error("Starting the encoder", status, m_session)};
    }

    NV_ENC_CREATE_BITSTREAM_BUFFER buffer{};
    buffer.version = NV_ENC_CREATE_BITSTREAM_BUFFER_VER;
    status = api.nvEncCreateBitstreamBuffer(m_session, &buffer);
    if (status != NV_ENC_SUCCESS) {
        return std::unexpected{m_library->error("Creating the output buffer", status, m_session)};
    }
    m_bitstream = buffer.bitstreamBuffer;
    return {};
}

Status NvencEncoder::register_input(ID3D11Texture2D& input) {
    NV_ENC_REGISTER_RESOURCE resource{};
    resource.version = NV_ENC_REGISTER_RESOURCE_VER;
    resource.resourceType = NV_ENC_INPUT_RESOURCE_TYPE_DIRECTX;
    resource.width = m_settings.width;
    resource.height = m_settings.height;
    resource.resourceToRegister = &input;
    resource.bufferFormat = NV_ENC_BUFFER_FORMAT_NV12;
    resource.bufferUsage = NV_ENC_INPUT_IMAGE;
    const NVENCSTATUS status = m_library->api().nvEncRegisterResource(m_session, &resource);
    if (status != NV_ENC_SUCCESS) {
        return std::unexpected{m_library->error("Registering the input frame", status, m_session)};
    }
    m_input = resource.registeredResource;
    return {};
}

Result<EncodedFrame> NvencEncoder::encode(bool keyframe) {
    const auto& api = m_library->api();
    NV_ENC_MAP_INPUT_RESOURCE map{};
    map.version = NV_ENC_MAP_INPUT_RESOURCE_VER;
    map.registeredResource = m_input;
    const NVENCSTATUS status = api.nvEncMapInputResource(m_session, &map);
    if (status != NV_ENC_SUCCESS) {
        return std::unexpected{m_library->error("Mapping the input frame", status, m_session)};
    }

    NV_ENC_PIC_PARAMS picture{};
    picture.version = NV_ENC_PIC_PARAMS_VER;
    picture.inputWidth = m_settings.width;
    picture.inputHeight = m_settings.height;
    picture.inputBuffer = map.mappedResource;
    picture.bufferFmt = map.mappedBufferFmt;
    picture.outputBitstream = m_bitstream;
    picture.pictureStruct = NV_ENC_PIC_STRUCT_FRAME;
    picture.inputTimeStamp = m_frame_index++;
    if (keyframe) {
        picture.encodePicFlags = static_cast<std::uint32_t>(NV_ENC_PIC_FLAG_FORCEIDR)
                                 | static_cast<std::uint32_t>(NV_ENC_PIC_FLAG_OUTPUT_SPSPPS);
    }
    // Returns early on failure; the input is unmapped either way.
    const auto encode_mapped = [this, &api, &picture] -> Result<EncodedFrame> {
        NVENCSTATUS outcome = api.nvEncEncodePicture(m_session, &picture);
        if (outcome != NV_ENC_SUCCESS) {
            return std::unexpected{m_library->error("Encoding a frame", outcome, m_session)};
        }
        NV_ENC_LOCK_BITSTREAM lock{};
        lock.version = NV_ENC_LOCK_BITSTREAM_VER;
        lock.outputBitstream = m_bitstream;
        outcome = api.nvEncLockBitstream(m_session, &lock);
        if (outcome != NV_ENC_SUCCESS) {
            return std::unexpected{
                m_library->error("Reading the encoded frame", outcome, m_session)
            };
        }
        const std::span bytes{
            static_cast<const std::byte*>(lock.bitstreamBufferPtr), lock.bitstreamSizeInBytes
        };
        EncodedFrame frame{
            .data = std::vector<std::byte>(bytes.begin(), bytes.end()),
            .keyframe = lock.pictureType == NV_ENC_PIC_TYPE_IDR,
        };
        api.nvEncUnlockBitstream(m_session, m_bitstream);
        return frame;
    };
    Result<EncodedFrame> result = encode_mapped();
    api.nvEncUnmapInputResource(m_session, map.mappedResource);
    return result;
}

// NOLINTEND(bugprone-invalid-enum-default-initialization)

} // namespace viewport::host

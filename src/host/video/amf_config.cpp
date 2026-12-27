#include "host/video/amf_config.hpp"

#include <AMF/components/ColorSpace.h>
#include <AMF/components/VideoEncoderHEVC.h>
#include <AMF/components/VideoEncoderVCE.h>

#include <cstdint>
#include <format>

#include "common/log.hpp"
#include "common/text.hpp"
#include "host/broker/stream_config.hpp"
#include "host/video/encoder_effort.hpp"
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
    log::warning(
        "AMF property {} not applied (error {})",
        to_utf8(name).value_or("?"),
        static_cast<int>(result)
    );
    return {};
}

[[nodiscard]] amf_int64 h264_preset(std::uint8_t effort) noexcept {
    switch (amf_preset(effort)) {
        case AmfPreset::Speed:
            return AMF_VIDEO_ENCODER_QUALITY_PRESET_SPEED;
        case AmfPreset::Balanced:
            return AMF_VIDEO_ENCODER_QUALITY_PRESET_BALANCED;
        case AmfPreset::Quality:
            return AMF_VIDEO_ENCODER_QUALITY_PRESET_QUALITY;
    }
    return AMF_VIDEO_ENCODER_QUALITY_PRESET_BALANCED;
}

[[nodiscard]] amf_int64 hevc_preset(std::uint8_t effort) noexcept {
    switch (amf_preset(effort)) {
        case AmfPreset::Speed:
            return AMF_VIDEO_ENCODER_HEVC_QUALITY_PRESET_SPEED;
        case AmfPreset::Balanced:
            return AMF_VIDEO_ENCODER_HEVC_QUALITY_PRESET_BALANCED;
        case AmfPreset::Quality:
            return AMF_VIDEO_ENCODER_HEVC_QUALITY_PRESET_QUALITY;
    }
    return AMF_VIDEO_ENCODER_HEVC_QUALITY_PRESET_BALANCED;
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
             set(encoder, AMF_VIDEO_ENCODER_QUALITY_PRESET, h264_preset(settings.effort), false),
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
                 amf_int64{AMF_VIDEO_CONVERTER_COLOR_PROFILE_FULL_709},
                 false),
             set(encoder,
                 AMF_VIDEO_ENCODER_OUTPUT_TRANSFER_CHARACTERISTIC,
                 amf_int64{AMF_COLOR_TRANSFER_CHARACTERISTIC_BT709},
                 false),
             set(encoder,
                 AMF_VIDEO_ENCODER_OUTPUT_COLOR_PRIMARIES,
                 amf_int64{AMF_COLOR_PRIMARIES_BT709},
                 false),
             set(encoder, AMF_VIDEO_ENCODER_FULL_RANGE_COLOR, true, false),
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
             set(
                 encoder, AMF_VIDEO_ENCODER_HEVC_QUALITY_PRESET, hevc_preset(settings.effort), false
             ),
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
                 amf_int64{AMF_VIDEO_CONVERTER_COLOR_PROFILE_FULL_709},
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
                 amf_int64{AMF_VIDEO_ENCODER_HEVC_NOMINAL_RANGE_FULL},
                 false),
         }) {
        if (!step) {
            return step;
        }
    }
    return {};
}

} // namespace

[[nodiscard]] Error amf_error(std::string_view what, AMF_RESULT result) {
    return Error{
        ErrorKind::Internal, std::format("{} failed (AMF error {})", what, static_cast<int>(result))
    };
}

Status configure_amf(amf::AMFComponent& encoder, const EncoderSettings& settings) {
    return settings.codec == protocol::Codec::Hevc ? configure_hevc(encoder, settings)
                                                   : configure_h264(encoder, settings);
}

} // namespace viewport::host

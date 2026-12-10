#include "host/video/encoder_choice.hpp"

#include <d3d11.h>

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "common/error.hpp"
#include "common/log.hpp"
#include "host/broker/stream_config.hpp"
#include "host/video/amf_encoder.hpp"
#include "host/video/gpu_device.hpp"
#include "host/video/nvenc_encoder.hpp"
#include "host/video/nvenc_library.hpp"
#include "host/video/qsv_encoder.hpp"
#include "host/video/video_encoder.hpp"

namespace viewport::host {

namespace {

[[nodiscard]] std::string_view describe(EncoderSupport support) {
    if (support.h264 && support.hevc) {
        return "H.264 and HEVC";
    }
    if (support.any()) {
        return support.hevc ? "HEVC" : "H.264";
    }
    return "no usable encoder";
}

/// The encoder support of `gpu`, logged once per probe.
[[nodiscard]] EncoderSupport probe_and_log(const GpuDevice& gpu) {
    const EncoderSupport support = probe_encoder(gpu);
    log::info("{}: {}", gpu.adapter_name, describe(support));
    return support;
}

} // namespace

EncoderSupport probe_encoder(const GpuDevice& gpu) {
    switch (gpu.vendor) {
        case GpuVendor::Nvidia: {
            const auto library = NvencLibrary::load();
            return library ? NvencEncoder::probe(**library, gpu) : EncoderSupport{};
        }
        case GpuVendor::Amd:
            return AmfEncoder::probe(gpu);
        case GpuVendor::Intel:
            return QsvEncoder::probe();
        case GpuVendor::Other:
            break;
    }
    return {};
}

Result<std::unique_ptr<VideoEncoder>>
create_encoder(const GpuDevice& gpu, const EncoderSettings& settings, ID3D11Texture2D& input) {
    Result<std::unique_ptr<VideoEncoder>> encoder =
        make_unexpected(ErrorKind::Unsupported, gpu.adapter_name + " has no supported encoder");
    switch (gpu.vendor) {
        case GpuVendor::Nvidia: {
            auto library = NvencLibrary::load();
            if (!library) {
                return std::unexpected{std::move(library.error())};
            }
            encoder = NvencEncoder::create(std::move(*library), gpu, settings, input);
            break;
        }
        case GpuVendor::Amd:
            encoder = AmfEncoder::create(gpu, settings, input);
            break;
        case GpuVendor::Intel:
            encoder = QsvEncoder::create(gpu, settings, input);
            break;
        case GpuVendor::Other:
            break;
    }
    return encoder;
}

Result<EncoderRoute> find_route(const GpuDevice& capture, const CodecPicker& pick) {
    if (const auto codec = pick(probe_and_log(capture))) {
        return EncoderRoute{.codec = *codec, .other = std::nullopt};
    }
    for (const auto& adapter : other_hardware_adapters(capture.luid)) {
        auto other = create_device_on(*adapter);
        if (!other) {
            log::warning("could not open another chip: {}", other.error().describe());
            continue;
        }
        if (const auto codec = pick(probe_and_log(*other))) {
            log::info(
                "encoding on {} (copied over from {})", other->adapter_name, capture.adapter_name
            );
            return EncoderRoute{.codec = *codec, .other = std::move(*other)};
        }
    }
    return make_unexpected(
        ErrorKind::Unsupported,
        "No graphics chip in this PC can encode video in a format the laptop can decode."
    );
}

} // namespace viewport::host

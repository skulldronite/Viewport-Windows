#include "host/video/encoder_choice.hpp"

#include <d3d11.h>

#include <format>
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

/// Probes `gpu`'s encoder and logs the result with the reasons for any refusal. A chip that
/// offers nothing `pick` accepts adds itself to `refusals`, for the error if no chip suits.
[[nodiscard]] std::optional<protocol::Codec>
probe_and_pick(const GpuDevice& gpu, const CodecPicker& pick, std::string& refusals) {
    const EncoderProbe probe = probe_encoder(gpu);
    if (probe.notes.empty()) {
        log::info("{}: {}", gpu.adapter_name, describe(probe.support));
    } else {
        log::info("{}: {} ({})", gpu.adapter_name, describe(probe.support), probe.notes);
    }
    auto codec = pick(probe.support);
    if (!codec) {
        refusals += std::format(
            " {}: {}.",
            gpu.adapter_name,
            probe.notes.empty() ? std::string{"no codec the connecting PC can play"} : probe.notes
        );
    }
    return codec;
}

} // namespace

EncoderProbe probe_encoder(const GpuDevice& gpu) {
    switch (gpu.vendor) {
        case GpuVendor::Nvidia: {
            const auto library = NvencLibrary::load();
            if (!library) {
                EncoderProbe probe;
                probe.note(library.error().message());
                return probe;
            }
            return NvencEncoder::probe(**library, gpu);
        }
        case GpuVendor::Amd:
            return AmfEncoder::probe(gpu);
        case GpuVendor::Intel:
            return QsvEncoder::probe(gpu);
        case GpuVendor::Other:
            break;
    }
    EncoderProbe probe;
    probe.note("Viewport has no encoder for this chip's maker");
    return probe;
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
    std::string refusals;
    if (const auto codec = probe_and_pick(capture, pick, refusals)) {
        return EncoderRoute{.codec = *codec, .other = std::nullopt};
    }
    for (const auto& adapter : other_hardware_adapters(capture.luid)) {
        auto other = create_device_on(*adapter);
        if (!other) {
            log::warning("could not open another chip: {}", other.error().describe());
            continue;
        }
        if (const auto codec = probe_and_pick(*other, pick, refusals)) {
            log::info(
                "encoding on {} (copied over from {})", other->adapter_name, capture.adapter_name
            );
            return EncoderRoute{.codec = *codec, .other = std::move(*other)};
        }
    }
    return make_unexpected(
        ErrorKind::Unsupported,
        "No graphics chip in the host PC can encode video the connecting PC can play." + refusals
    );
}

} // namespace viewport::host

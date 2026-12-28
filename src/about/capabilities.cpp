#include "about/capabilities.hpp"

#include <string_view>

#include "client/video/video_device.hpp"
#include "host/video/encoder_choice.hpp"
#include "host/video/gpu_device.hpp"

namespace viewport::about {

namespace {

void add_encoders(const host::GpuDevice& gpu, Codecs& codecs) {
    const auto probe = host::probe_encoder(gpu);
    codecs.h264 = codecs.h264 || probe.support.h264;
    codecs.h265 = codecs.h265 || probe.support.hevc;
}

[[nodiscard]] Codecs encoders() {
    Codecs codecs;
    LUID first{};
    if (const auto primary = host::create_device_for_primary_output()) {
        first = primary->luid;
        add_encoders(*primary, codecs);
    }
    for (const auto& adapter : host::other_hardware_adapters(first)) {
        if (const auto other = host::create_device_on(*adapter)) {
            add_encoders(*other, codecs);
        }
    }
    return codecs;
}

} // namespace

Capabilities probe_capabilities() {
    Capabilities found{.decode = {}, .encode = encoders()};
    if (const auto device = client::create_video_device()) {
        found.decode = {.h264 = device->decoders.h264, .h265 = device->decoders.hevc_main};
    }
    return found;
}

std::string_view describe(const Codecs& codecs) {
    if (codecs.h264 && codecs.h265) {
        return "H.264 and H.265";
    }
    if (codecs.h264) {
        return "H.264";
    }
    return codecs.h265 ? "H.265" : "none";
}

} // namespace viewport::about

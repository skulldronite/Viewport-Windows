// How an AMF encoder component is set up: the low-latency settings every encoder here shares
// (see video_encoder.hpp), in AMD's names.

#pragma once

#include <AMF/components/Component.h>

#include <string_view>

#include "common/error.hpp"
#include "host/video/video_encoder.hpp"

namespace viewport::host {

/// The error for an AMF call that failed.
[[nodiscard]] Error amf_error(std::string_view what, AMF_RESULT result);

/// Sets `encoder`, a component for `settings.codec`, up before it is initialised.
[[nodiscard]] Status configure_amf(amf::AMFComponent& encoder, const EncoderSettings& settings);

} // namespace viewport::host

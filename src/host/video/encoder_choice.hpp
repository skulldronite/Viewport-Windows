// Which chip encodes, and with which vendor's encoder.
//
// The chip driving the primary monitor captures the desktop and, whenever it can, encodes it
// too (no copying between chips). On an Optimus laptop that is the Intel chip. Only if its
// encoder lacks a suitable codec are the other chips asked, in Windows' order; the first that
// has one encodes, fed by a FrameBridge. On a PC whose capturing chip can encode, no other chip
// is ever touched.

#pragma once

#include <d3d11.h>

#include <functional>
#include <memory>
#include <optional>

#include "common/error.hpp"
#include "host/broker/stream_config.hpp"
#include "host/video/gpu_device.hpp"
#include "host/video/video_encoder.hpp"
#include "protocol/control_messages.hpp"

namespace viewport::host {

/// The codecs the encoder of `gpu`'s vendor offers on it (none for unknown vendors), with the
/// reasons for what it refused.
[[nodiscard]] EncoderProbe probe_encoder(const GpuDevice& gpu);

/// Creates the vendor's encoder on `gpu`, reading `input` (an NV12 texture on gpu's device).
[[nodiscard]] Result<std::unique_ptr<VideoEncoder>>
create_encoder(const GpuDevice& gpu, const EncoderSettings& settings, ID3D11Texture2D& input);

/// Picks a codec from what an encoder offers; std::nullopt if none suits.
using CodecPicker = std::function<std::optional<protocol::Codec>(EncoderSupport)>;

struct EncoderRoute {
    protocol::Codec codec = protocol::Codec::H264;
    /// The chip that encodes, if not the capturing one.
    std::optional<GpuDevice> other;
};

/// The capturing chip if `pick` finds a codec in its encoder, otherwise the first other chip
/// where it does. Fails if no chip has one.
[[nodiscard]] Result<EncoderRoute> find_route(const GpuDevice& capture, const CodecPicker& pick);

} // namespace viewport::host

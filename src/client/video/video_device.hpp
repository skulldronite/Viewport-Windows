// The client's Direct3D 11 device: decodes (D3D11VA) and displays on the same GPU, so decoded
// pictures are shown straight from video memory with no copies.
//
// It also records where this GPU's video is decoded (see decoder_choice.hpp): on a GPU on the
// list the processor decodes instead. The codecs offered to the host still follow the GPU's
// hardware decoders, so such a GPU gets the codec it was built for (H.264 on an HD 4000), which is
// also the cheaper one to decode on the processor.

#pragma once

#include <d3d11.h>

#include <wil/com.h>

#include <cstdint>
#include <string>

#include "client/video/decoder_choice.hpp"
#include "common/error.hpp"

namespace viewport::client {

/// Hardware decoders the GPU offers with NV12 output (8-bit 4:2:0).
struct DecoderSupport {
    bool h264 = false;
    bool hevc_main = false;
};

struct VideoDevice {
    wil::com_ptr_nothrow<ID3D11Device> device;
    wil::com_ptr_nothrow<ID3D11DeviceContext> context;
    DecoderSupport decoders;
    std::string adapter_name;
    std::string driver_version;  ///< e.g. "20.19.15.4531"; "unknown" if Windows does not say.
    std::uint32_t vendor_id = 0; ///< PCI vendor (0x8086 Intel, 0x10DE NVIDIA); 0 if unknown.
    std::uint32_t device_id = 0; ///< PCI device, which identifies the GPU model; 0 if unknown.
    DecoderChoice decoder;       ///< Where this GPU's video is decoded.
};

/// Creates the device on the default adapter with video support enabled, and probes its decoders.
[[nodiscard]] Result<VideoDevice> create_video_device();

} // namespace viewport::client

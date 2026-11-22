// The Direct3D 11 device used for capture, conversion and encoding.
//
// It is created on the adapter that drives the captured monitor, so the desktop image never
// crosses between GPUs: capture, scaling and NVENC all work on the same video memory.

#pragma once

#include <d3d11.h>
#include <dxgi1_6.h>

#include <wil/com.h>

#include <string>

#include "common/error.hpp"

namespace viewport::host {

struct GpuDevice {
    wil::com_ptr_nothrow<ID3D11Device> device;
    wil::com_ptr_nothrow<ID3D11DeviceContext> context;
    wil::com_ptr_nothrow<IDXGIOutput1> output; ///< The monitor being captured.
    std::string adapter_name;                  ///< e.g. "NVIDIA GeForce RTX 2080 SUPER"
};

/// Creates the device for the primary monitor (the one with the taskbar's origin at 0,0).
[[nodiscard]] Result<GpuDevice> create_device_for_primary_output();

} // namespace viewport::host

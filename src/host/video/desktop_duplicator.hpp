// Captures the desktop with DXGI Desktop Duplication.
//
// Each new desktop image is copied into a texture owned by this object and the duplication frame
// is released immediately, so Windows is never held waiting for us. The copy can be read by
// shaders. Desktop Duplication delivers an image only when something changed.

#pragma once

#include <d3d11.h>
#include <dxgi1_6.h>

#include <wil/com.h>

#include <chrono>
#include <cstdint>

#include "common/error.hpp"
#include "host/broker/stream_config.hpp"
#include "host/video/gpu_device.hpp"

namespace viewport::host {

class DesktopDuplicator {
public:
    /// Starts duplicating `gpu.output`, asking for 8-bit BGRA so HDR or 10-bit desktops do not
    /// change the format the converter receives.
    [[nodiscard]] static Result<DesktopDuplicator> create(const GpuDevice& gpu);

    /// Waits up to `timeout` for a new desktop image. true: image() now holds it. false: no
    /// change. ErrorKind::Closed: access was lost (resolution change, full-screen exclusive
    /// app, secure desktop); create a new duplicator.
    [[nodiscard]] Result<bool> acquire(std::chrono::milliseconds timeout);

    /// The latest captured image (BGRA, shader-readable). Valid once acquire() returned true.
    [[nodiscard]] ID3D11Texture2D* image() const noexcept { return m_image.get(); }

    [[nodiscard]] SourceSize size() const noexcept { return m_size; }

private:
    DesktopDuplicator() = default;

    wil::com_ptr_nothrow<ID3D11DeviceContext> m_context;
    wil::com_ptr_nothrow<IDXGIOutputDuplication> m_duplication;
    wil::com_ptr_nothrow<ID3D11Texture2D> m_image;
    SourceSize m_size;
};

} // namespace viewport::host

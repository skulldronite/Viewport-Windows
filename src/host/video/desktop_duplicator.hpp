// Captures the desktop with DXGI Desktop Duplication.
//
// Each new desktop image is copied into a texture owned by this object and the duplication frame
// is released immediately, so Windows is never held waiting for us. The copy can be read by
// shaders. Desktop Duplication delivers an image only when something changed.
//
// The mouse pointer is not part of the image. Its shape and visibility are collected from the
// same frames and handed out through take_pointer_update(); the first report of a new duplicator
// always includes visibility, so a client learns the pointer state after every rebuild.

#pragma once

#include <d3d11.h>
#include <dxgi1_6.h>

#include <wil/com.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

#include "common/error.hpp"
#include "host/broker/stream_config.hpp"
#include "host/video/gpu_device.hpp"
#include "host/video/pointer_shape.hpp"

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

    /// How long before acquire() returned the latest image was put on screen (DWM's present
    /// time), in microseconds; 0 if unknown.
    [[nodiscard]] std::uint64_t image_age_us() const noexcept { return m_image_age_us; }

    /// Pointer changes seen by acquire() since the last call.
    [[nodiscard]] PointerUpdate take_pointer_update() noexcept {
        return std::exchange(m_pointer, {});
    }

private:
    DesktopDuplicator() = default;

    void collect_pointer(const DXGI_OUTDUPL_FRAME_INFO& info);

    wil::com_ptr_nothrow<ID3D11DeviceContext> m_context;
    wil::com_ptr_nothrow<IDXGIOutputDuplication> m_duplication;
    wil::com_ptr_nothrow<ID3D11Texture2D> m_image;
    SourceSize m_size;
    std::uint64_t m_image_age_us = 0;

    PointerUpdate m_pointer;                 ///< Not yet taken.
    std::optional<bool> m_pointer_visible;   ///< As last reported.
    std::vector<std::byte> m_pointer_buffer; ///< Reused for shape data.
};

} // namespace viewport::host

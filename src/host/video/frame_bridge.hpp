// Moves the NV12 picture from the GPU that captures it to another GPU that encodes it.
//
// Used only when the chip driving the monitor has no encoder for the stream's codec. The copy
// goes through the processor (GPU -> memory -> GPU), which takes a few milliseconds at 1080p but
// works between any two chips, whatever their drivers.

#pragma once

#include <d3d11.h>

#include <wil/com.h>

#include <cstddef>

#include "common/error.hpp"
#include "host/video/gpu_device.hpp"

namespace viewport::host {

class FrameBridge {
public:
    /// `source` is the NV12 texture on `from` to copy each time; the copy lands in output().
    [[nodiscard]] static Result<FrameBridge>
    create(const GpuDevice& from, const GpuDevice& to, ID3D11Texture2D& source);

    /// The NV12 texture on the encoding GPU.
    [[nodiscard]] ID3D11Texture2D* output() const noexcept { return m_output.get(); }

    /// Copies the source's current contents to output().
    [[nodiscard]] Status copy();

private:
    FrameBridge() = default;

    wil::com_ptr_nothrow<ID3D11DeviceContext> m_from;
    wil::com_ptr_nothrow<ID3D11DeviceContext> m_to;
    wil::com_ptr_nothrow<ID3D11Texture2D> m_source;
    wil::com_ptr_nothrow<ID3D11Texture2D> m_read;  ///< Staging on `from`, CPU-readable.
    wil::com_ptr_nothrow<ID3D11Texture2D> m_write; ///< Staging on `to`, CPU-writable.
    wil::com_ptr_nothrow<ID3D11Texture2D> m_output;
    std::size_t m_width = 0;
    std::size_t m_height = 0;
};

} // namespace viewport::host

// Uploads a picture decoded on the CPU (8-bit 4:2:0: separate Y, U and V planes) into two GPU
// textures the display shader samples like an NV12 picture: luma as R8, chroma as R8G8 with U
// and V interleaved. Used when decoding in software instead of on the GPU's video engine.

#pragma once

#include <d3d11.h>

#include <wil/com.h>

#include <cstdint>

#include "common/error.hpp"

namespace viewport::client {

/// A CPU-decoded 4:2:0 picture's planes (borrowed from the decoder).
struct CpuPlanes {
    const std::uint8_t* y = nullptr;
    const std::uint8_t* u = nullptr;
    const std::uint8_t* v = nullptr;
    int y_stride = 0; ///< Bytes from one row to the next.
    int u_stride = 0;
    int v_stride = 0;
};

class PlaneUploader {
public:
    /// Copies the planes of a `width` x `height` picture into the textures.
    [[nodiscard]] Status upload(
        ID3D11Device& device,
        ID3D11DeviceContext& context,
        const CpuPlanes& planes,
        int width,
        int height
    );

    [[nodiscard]] ID3D11ShaderResourceView* luma() const noexcept { return m_luma_view.get(); }
    [[nodiscard]] ID3D11ShaderResourceView* chroma() const noexcept { return m_chroma_view.get(); }

private:
    /// (Re)creates the textures for this picture size.
    [[nodiscard]] Status prepare(ID3D11Device& device, int width, int height);

    wil::com_ptr_nothrow<ID3D11Texture2D> m_luma;
    wil::com_ptr_nothrow<ID3D11Texture2D> m_chroma;
    wil::com_ptr_nothrow<ID3D11ShaderResourceView> m_luma_view;
    wil::com_ptr_nothrow<ID3D11ShaderResourceView> m_chroma_view;
    int m_width = 0;
    int m_height = 0;
};

} // namespace viewport::client

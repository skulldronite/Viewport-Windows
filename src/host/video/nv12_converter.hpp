// Converts the captured BGRA desktop into the NV12 frame NVENC encodes, scaling on the GPU.
//
// Two pixel-shader passes write straight into the planes of one NV12 texture (an R8 view for luma,
// an R8G8 view for chroma), so the image never leaves video memory. Scaling uses area averaging
// (four bilinear taps covering each output pixel's footprint): sharp text when shrinking 1440p to
// 1080p, an exact copy at 1:1. Colour is BT.709 limited range. A turned source (see
// host/video/rotation.hpp) is turned back on the way, so the output is always upright.

#pragma once

#include <d3d11.h>

#include <wil/com.h>

#include "common/error.hpp"
#include "host/broker/stream_config.hpp"
#include "host/video/gpu_device.hpp"
#include "host/video/rotation.hpp"

namespace viewport::host {

class Nv12Converter {
public:
    /// `source` is the size of the images convert() receives; `rotation` how the desktop is
    /// turned relative to them; `target` the upright output size, with even dimensions (NV12
    /// halves chroma in both directions).
    [[nodiscard]] static Result<Nv12Converter>
    create(const GpuDevice& gpu, SourceSize source, SourceSize target, Rotation rotation = {});

    /// Renders `source` (BGRA, source-sized, shader-readable) into output(), upright.
    [[nodiscard]] Status convert(ID3D11Texture2D& source);

    /// The NV12 frame (target-sized), ready for the encoder.
    [[nodiscard]] ID3D11Texture2D* output() const noexcept { return m_output.get(); }

    [[nodiscard]] SourceSize target_size() const noexcept { return m_target; }

private:
    Nv12Converter() = default;

    [[nodiscard]] Status create_shaders(ID3D11Device& device);
    [[nodiscard]] Status create_resources(ID3D11Device& device);

    void draw_pass(
        ID3D11RenderTargetView* target,
        ID3D11PixelShader* shader,
        float tap_offset_x,
        float tap_offset_y,
        UINT width,
        UINT height
    );

    wil::com_ptr_nothrow<ID3D11Device> m_device;
    wil::com_ptr_nothrow<ID3D11DeviceContext> m_context;
    wil::com_ptr_nothrow<ID3D11VertexShader> m_vertex_shader;
    wil::com_ptr_nothrow<ID3D11PixelShader> m_luma_shader;
    wil::com_ptr_nothrow<ID3D11PixelShader> m_chroma_shader;
    wil::com_ptr_nothrow<ID3D11SamplerState> m_sampler;
    wil::com_ptr_nothrow<ID3D11Buffer> m_constants;
    wil::com_ptr_nothrow<ID3D11Texture2D> m_output;
    wil::com_ptr_nothrow<ID3D11RenderTargetView> m_luma_target;
    wil::com_ptr_nothrow<ID3D11RenderTargetView> m_chroma_target;

    /// Shader view of the last source texture (the duplicator reuses one texture).
    ID3D11Texture2D* m_source_texture = nullptr;
    wil::com_ptr_nothrow<ID3D11ShaderResourceView> m_source_view;

    SourceSize m_source;
    SourceSize m_target;
    Rotation m_rotation = Rotation::None;
};

} // namespace viewport::host

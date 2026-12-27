// Draws the NV12 luma plane from the captured BGRA desktop, scaled with a Catmull-Rom filter.
//
// Brightness carries the detail the eye reads, so it gets the better filter (colour is halved by
// NV12 anyway and stays area-averaged). Two passes, rows then columns, so the cost grows with the
// filter's width and not its area. A turned source is turned back on the way.

#pragma once

#include <d3d11.h>

#include <wil/com.h>

#include "common/error.hpp"
#include "host/broker/stream_config.hpp"
#include "host/video/rotation.hpp"

namespace viewport::host {

class LumaScaler {
public:
    /// Empty; use create().
    LumaScaler() = default;

    /// Sizes as for Nv12Converter::create().
    [[nodiscard]] static Result<LumaScaler>
    create(ID3D11Device& device, SourceSize source, SourceSize target, Rotation rotation);

    /// Renders into `plane` (the R8 view of the NV12 frame). The caller has set the full-screen
    /// vertex shader and topology and bound the source image to pixel shader slot 0.
    void draw(ID3D11DeviceContext& context, ID3D11RenderTargetView& plane) const;

private:
    [[nodiscard]] Status create_shaders(ID3D11Device& device);
    [[nodiscard]] Status create_buffers(ID3D11Device& device, SourceSize source, Rotation rotation);

    wil::com_ptr_nothrow<ID3D11PixelShader> m_rows_shader;
    wil::com_ptr_nothrow<ID3D11PixelShader> m_columns_shader;
    wil::com_ptr_nothrow<ID3D11Buffer> m_constants;
    wil::com_ptr_nothrow<ID3D11RenderTargetView> m_rows_target; ///< Output-wide, desktop-tall.
    wil::com_ptr_nothrow<ID3D11ShaderResourceView> m_rows_view;

    SourceSize m_target;
    UINT m_desktop_height = 0;
};

} // namespace viewport::host

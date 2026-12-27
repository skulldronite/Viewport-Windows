#include "host/video/luma_scaler.hpp"

#include <d3d11.h>

#include <wil/com.h>

#include <array>
#include <span>
#include <utility>

#include "common/error.hpp"
#include "g_luma_columns_ps.h"
#include "g_luma_rows_ps.h"

namespace viewport::host {

namespace {

/// Mirrors the Scale cbuffer in shaders/luma_scale.hlsli.
struct alignas(16) ScaleConstants {
    std::array<float, 2> image_origin{};
    std::array<float, 2> image_axis_u{};
    std::array<float, 2> image_axis_v{};
    std::array<float, 2> desktop_extent{};
    std::array<float, 2> image_extent{};
    std::array<float, 2> shrink{};
};

[[nodiscard]] Status check(HRESULT result, const char* what) {
    if (FAILED(result)) {
        return std::unexpected{hresult_error(what, result)};
    }
    return {};
}

void set_viewport(ID3D11DeviceContext& context, UINT width, UINT height) {
    const D3D11_VIEWPORT viewport{
        .TopLeftX = 0.0F,
        .TopLeftY = 0.0F,
        .Width = static_cast<float>(width),
        .Height = static_cast<float>(height),
        .MinDepth = 0.0F,
        .MaxDepth = 1.0F,
    };
    context.RSSetViewports(1, &viewport);
}

} // namespace

Result<LumaScaler>
LumaScaler::create(ID3D11Device& device, SourceSize source, SourceSize target, Rotation rotation) {
    LumaScaler scaler;
    scaler.m_target = target;
    scaler.m_desktop_height = desktop_size(source, rotation).height;
    if (auto status = scaler.create_shaders(device); !status) {
        return std::unexpected{std::move(status.error())};
    }
    if (auto status = scaler.create_buffers(device, source, rotation); !status) {
        return std::unexpected{std::move(status.error())};
    }
    return scaler;
}

Status LumaScaler::create_shaders(ID3D11Device& device) {
    const std::span rows{g_luma_rows_ps};
    const std::span columns{g_luma_columns_ps};
    if (auto status = check(
            device.CreatePixelShader(rows.data(), rows.size(), nullptr, m_rows_shader.put()),
            "Creating the row scaling shader"
        );
        !status) {
        return status;
    }
    return check(
        device.CreatePixelShader(columns.data(), columns.size(), nullptr, m_columns_shader.put()),
        "Creating the column scaling shader"
    );
}

Status LumaScaler::create_buffers(ID3D11Device& device, SourceSize source, Rotation rotation) {
    const SourceSize desktop = desktop_size(source, rotation);
    const UvMapping mapping = uv_mapping(rotation);
    const ScaleConstants constants{
        .image_origin = mapping.origin,
        .image_axis_u = mapping.axis_u,
        .image_axis_v = mapping.axis_v,
        .desktop_extent = {static_cast<float>(desktop.width), static_cast<float>(desktop.height)},
        .image_extent = {static_cast<float>(source.width), static_cast<float>(source.height)},
        .shrink = {
            static_cast<float>(desktop.width) / static_cast<float>(m_target.width),
            static_cast<float>(desktop.height) / static_cast<float>(m_target.height),
        },
    };
    D3D11_BUFFER_DESC buffer{};
    buffer.ByteWidth = sizeof(ScaleConstants);
    buffer.Usage = D3D11_USAGE_IMMUTABLE;
    buffer.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    const D3D11_SUBRESOURCE_DATA data{
        .pSysMem = &constants,
        .SysMemPitch = 0,
        .SysMemSlicePitch = 0,
    };
    if (auto status = check(
            device.CreateBuffer(&buffer, &data, m_constants.put()), "Creating the scaling constants"
        );
        !status) {
        return status;
    }

    D3D11_TEXTURE2D_DESC texture{};
    texture.Width = m_target.width;
    texture.Height = desktop.height;
    texture.MipLevels = 1;
    texture.ArraySize = 1;
    texture.Format = DXGI_FORMAT_R16_FLOAT;
    texture.SampleDesc.Count = 1;
    texture.Usage = D3D11_USAGE_DEFAULT;
    texture.BindFlags =
        static_cast<UINT>(D3D11_BIND_RENDER_TARGET) | static_cast<UINT>(D3D11_BIND_SHADER_RESOURCE);
    wil::com_ptr_nothrow<ID3D11Texture2D> rows;
    if (auto status = check(
            device.CreateTexture2D(&texture, nullptr, rows.put()), "Creating the scaled rows"
        );
        !status) {
        return status;
    }
    if (auto status = check(
            device.CreateRenderTargetView(rows.get(), nullptr, m_rows_target.put()),
            "Creating the scaled rows' target"
        );
        !status) {
        return status;
    }
    return check(
        device.CreateShaderResourceView(rows.get(), nullptr, m_rows_view.put()),
        "Viewing the scaled rows"
    );
}

void LumaScaler::draw(ID3D11DeviceContext& context, ID3D11RenderTargetView& plane) const {
    const std::array buffers{m_constants.get()};
    context.PSSetConstantBuffers(1, 1, buffers.data());

    const std::array rows_target{m_rows_target.get()};
    context.OMSetRenderTargets(1, rows_target.data(), nullptr);
    set_viewport(context, m_target.width, m_desktop_height);
    context.PSSetShader(m_rows_shader.get(), nullptr, 0);
    context.Draw(3, 0);

    // Binding the plane first releases the rows as a target, so they can be read.
    const std::array plane_target{&plane};
    context.OMSetRenderTargets(1, plane_target.data(), nullptr);
    const std::array rows_view{m_rows_view.get()};
    context.PSSetShaderResources(1, 1, rows_view.data());
    set_viewport(context, m_target.width, m_target.height);
    context.PSSetShader(m_columns_shader.get(), nullptr, 0);
    context.Draw(3, 0);

    const std::array<ID3D11ShaderResourceView*, 1> no_views{};
    context.PSSetShaderResources(1, 1, no_views.data());
}

} // namespace viewport::host

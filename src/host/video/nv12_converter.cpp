#include "host/video/nv12_converter.hpp"

#include <windows.h>

#include <d3d11.h>

#include <wil/com.h>

#include <algorithm>
#include <array>
#include <span>
#include <utility>

#include "common/error.hpp"
#include "host/broker/stream_config.hpp"
#include "host/video/gpu_device.hpp"

// Bytecode generated at build time by cmake/Shaders.cmake.
#include "g_fullscreen_vs.h"
#include "g_nv12_chroma_ps.h"
#include "g_nv12_luma_ps.h"

namespace viewport::host {

namespace {

/// Mirrors the Sampling cbuffer in shaders/nv12_common.hlsli.
struct alignas(16) SamplingConstants {
    std::array<float, 2> tap_offset{};
    std::array<float, 2> origin{};
    std::array<float, 2> axis_u{};
    std::array<float, 2> axis_v{};
};

/// Taps per axis in the sampling pattern (2 x 2).
constexpr float k_taps_per_axis = 2.0F;
/// One chroma value covers this many luma pixels per axis (NV12 is 4:2:0).
constexpr float k_chroma_subsampling = 2.0F;

/// UV offset of the four taps so they cover `footprint` source texels per output texel:
/// two bilinear taps `d` texels apart span about d + 1 texels, so d = footprint - 1, and each
/// tap sits d / 2 from the centre.
[[nodiscard]] float tap_offset(float footprint_texels, float source_extent) noexcept {
    return std::max(footprint_texels - 1.0F, 0.0F) / k_taps_per_axis / source_extent;
}

template <typename Interface, typename Create>
[[nodiscard]] Result<wil::com_ptr_nothrow<Interface>> make(Create create, const char* what) {
    wil::com_ptr_nothrow<Interface> object;
    if (const HRESULT result = create(object.put()); FAILED(result)) {
        return std::unexpected{hresult_error(what, result)};
    }
    return object;
}

} // namespace

Result<Nv12Converter> Nv12Converter::create(
    const GpuDevice& gpu, SourceSize source, SourceSize target, Rotation rotation
) {
    if (target.width % 2 != 0 || target.height % 2 != 0 || target.width == 0
        || target.height == 0) {
        return make_unexpected(ErrorKind::InvalidArgument, "NV12 output needs even dimensions");
    }
    ID3D11Device& device = *gpu.device;
    Nv12Converter converter;
    converter.m_device = gpu.device;
    converter.m_context = gpu.context;
    converter.m_source = source;
    converter.m_target = target;
    converter.m_rotation = rotation;

    if (auto status = converter.create_shaders(device); !status) {
        return std::unexpected{std::move(status.error())};
    }
    if (auto status = converter.create_resources(device); !status) {
        return std::unexpected{std::move(status.error())};
    }
    return converter;
}

Status Nv12Converter::create_shaders(ID3D11Device& device) {
    const std::span vertex_code{g_fullscreen_vs};
    const std::span luma_code{g_nv12_luma_ps};
    const std::span chroma_code{g_nv12_chroma_ps};
    auto vertex = make<ID3D11VertexShader>(
        [&](auto** out) {
            return device.CreateVertexShader(vertex_code.data(), vertex_code.size(), nullptr, out);
        },
        "Creating the vertex shader"
    );
    if (!vertex) {
        return std::unexpected{std::move(vertex.error())};
    }
    auto luma = make<ID3D11PixelShader>(
        [&](auto** out) {
            return device.CreatePixelShader(luma_code.data(), luma_code.size(), nullptr, out);
        },
        "Creating the luma shader"
    );
    if (!luma) {
        return std::unexpected{std::move(luma.error())};
    }
    auto chroma = make<ID3D11PixelShader>(
        [&](auto** out) {
            return device.CreatePixelShader(chroma_code.data(), chroma_code.size(), nullptr, out);
        },
        "Creating the chroma shader"
    );
    if (!chroma) {
        return std::unexpected{std::move(chroma.error())};
    }
    m_vertex_shader = std::move(*vertex);
    m_luma_shader = std::move(*luma);
    m_chroma_shader = std::move(*chroma);
    return {};
}

Status Nv12Converter::create_resources(ID3D11Device& device) {
    const D3D11_SAMPLER_DESC sampler{
        .Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR,
        .AddressU = D3D11_TEXTURE_ADDRESS_CLAMP,
        .AddressV = D3D11_TEXTURE_ADDRESS_CLAMP,
        .AddressW = D3D11_TEXTURE_ADDRESS_CLAMP,
        .MipLODBias = 0.0F,
        .MaxAnisotropy = 1,
        .ComparisonFunc = D3D11_COMPARISON_NEVER,
        .BorderColor = {},
        .MinLOD = 0.0F,
        .MaxLOD = D3D11_FLOAT32_MAX,
    };
    if (const HRESULT result = device.CreateSamplerState(&sampler, m_sampler.put());
        FAILED(result)) {
        return std::unexpected{hresult_error("Creating the sampler", result)};
    }

    D3D11_BUFFER_DESC constants{};
    constants.ByteWidth = sizeof(SamplingConstants);
    constants.Usage = D3D11_USAGE_DEFAULT;
    constants.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    if (const HRESULT result = device.CreateBuffer(&constants, nullptr, m_constants.put());
        FAILED(result)) {
        return std::unexpected{hresult_error("Creating the shader constants", result)};
    }

    D3D11_TEXTURE2D_DESC texture{};
    texture.Width = m_target.width;
    texture.Height = m_target.height;
    texture.MipLevels = 1;
    texture.ArraySize = 1;
    texture.Format = DXGI_FORMAT_NV12;
    texture.SampleDesc.Count = 1;
    texture.Usage = D3D11_USAGE_DEFAULT;
    texture.BindFlags = D3D11_BIND_RENDER_TARGET;
    if (const HRESULT result = device.CreateTexture2D(&texture, nullptr, m_output.put());
        FAILED(result)) {
        return std::unexpected{hresult_error("Creating the NV12 frame", result)};
    }

    // On NV12, an R8 view addresses the luma plane and an R8G8 view the chroma plane.
    D3D11_RENDER_TARGET_VIEW_DESC view{};
    view.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
    view.Format = DXGI_FORMAT_R8_UNORM;
    if (const HRESULT result =
            device.CreateRenderTargetView(m_output.get(), &view, m_luma_target.put());
        FAILED(result)) {
        return std::unexpected{hresult_error("Creating the luma view", result)};
    }
    view.Format = DXGI_FORMAT_R8G8_UNORM;
    if (const HRESULT result =
            device.CreateRenderTargetView(m_output.get(), &view, m_chroma_target.put());
        FAILED(result)) {
        return std::unexpected{hresult_error("Creating the chroma view", result)};
    }
    return {};
}

Status Nv12Converter::convert(ID3D11Texture2D& source) {
    if (&source != m_source_texture) {
        m_source_view.reset();
        const HRESULT result =
            m_device->CreateShaderResourceView(&source, nullptr, m_source_view.put());
        if (FAILED(result)) {
            return std::unexpected{hresult_error("Viewing the captured frame", result)};
        }
        m_source_texture = &source;
    }

    ID3D11DeviceContext& context = *m_context;
    context.IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context.IASetInputLayout(nullptr);
    context.VSSetShader(m_vertex_shader.get(), nullptr, 0);
    const std::array views{m_source_view.get()};
    context.PSSetShaderResources(0, 1, views.data());
    const std::array samplers{m_sampler.get()};
    context.PSSetSamplers(0, 1, samplers.data());
    const std::array buffers{m_constants.get()};
    context.PSSetConstantBuffers(0, 1, buffers.data());

    // Scale factors along the output's axes, measured on the upright desktop.
    const SourceSize desktop = desktop_size(m_source, m_rotation);
    const float ratio_x = static_cast<float>(desktop.width) / static_cast<float>(m_target.width);
    const float ratio_y = static_cast<float>(desktop.height) / static_cast<float>(m_target.height);
    // The taps step along the source's own axes; on a quarter turn its x runs along the
    // output's y.
    const bool swapped = swaps_axes(m_rotation);
    const float ratio_source_x = swapped ? ratio_y : ratio_x;
    const float ratio_source_y = swapped ? ratio_x : ratio_y;
    const auto source_width = static_cast<float>(m_source.width);
    const auto source_height = static_cast<float>(m_source.height);

    // Luma: one output pixel covers `ratio` source texels. Chroma: one value covers twice that.
    draw_pass(
        m_luma_target.get(),
        m_luma_shader.get(),
        tap_offset(ratio_source_x, source_width),
        tap_offset(ratio_source_y, source_height),
        m_target.width,
        m_target.height
    );
    draw_pass(
        m_chroma_target.get(),
        m_chroma_shader.get(),
        tap_offset(k_chroma_subsampling * ratio_source_x, source_width),
        tap_offset(k_chroma_subsampling * ratio_source_y, source_height),
        m_target.width / 2U,
        m_target.height / 2U
    );

    // Unbind so the next capture copy and the encoder never see these resources bound.
    const std::array<ID3D11ShaderResourceView*, 1> no_views{};
    context.PSSetShaderResources(0, 1, no_views.data());
    context.OMSetRenderTargets(0, nullptr, nullptr);
    return {};
}

void Nv12Converter::draw_pass(
    ID3D11RenderTargetView* target,
    ID3D11PixelShader* shader,
    float tap_offset_x,
    float tap_offset_y,
    UINT width,
    UINT height
) {
    const UvMapping mapping = uv_mapping(m_rotation);
    const SamplingConstants constants{
        .tap_offset = {tap_offset_x, tap_offset_y},
        .origin = mapping.origin,
        .axis_u = mapping.axis_u,
        .axis_v = mapping.axis_v,
    };
    m_context->UpdateSubresource(m_constants.get(), 0, nullptr, &constants, 0, 0);
    const D3D11_VIEWPORT viewport{
        .TopLeftX = 0.0F,
        .TopLeftY = 0.0F,
        .Width = static_cast<float>(width),
        .Height = static_cast<float>(height),
        .MinDepth = 0.0F,
        .MaxDepth = 1.0F,
    };
    m_context->RSSetViewports(1, &viewport);
    m_context->OMSetRenderTargets(1, &target, nullptr);
    m_context->PSSetShader(shader, nullptr, 0);
    m_context->Draw(3, 0);
}

} // namespace viewport::host

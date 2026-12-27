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
#include "protocol/full_colour.hpp"

// Bytecode generated at build time by cmake/Shaders.cmake.
#include "g_fullscreen_vs.h"
#include "g_nv12_chroma_ps.h"
#include "g_nv12_colour_even_rows_ps.h"
#include "g_nv12_colour_odd_columns_ps.h"
#include "g_nv12_colour_odd_rows_ps.h"

namespace viewport::host {

namespace {

/// Mirrors the Sampling cbuffer in shaders/nv12_common.hlsli.
struct alignas(16) SamplingConstants {
    std::array<float, 2> tap_offset{};
    std::array<float, 2> origin{};
    std::array<float, 2> axis_u{};
    std::array<float, 2> axis_v{};
    std::array<float, 2> picture_size{};
    float colour_top = 0.0F;
    float unused = 0.0F;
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
    const GpuDevice& gpu, SourceSize source, SourceSize target, Rotation rotation, bool full_colour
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
    converter.m_full_colour = full_colour;

    if (auto status = converter.create_shaders(device); !status) {
        return std::unexpected{std::move(status.error())};
    }
    if (auto status = converter.create_resources(device); !status) {
        return std::unexpected{std::move(status.error())};
    }
    auto scaler = LumaScaler::create(device, source, target, rotation);
    if (!scaler) {
        return std::unexpected{std::move(scaler.error())};
    }
    converter.m_luma = std::move(*scaler);
    return converter;
}

Status Nv12Converter::create_shaders(ID3D11Device& device) {
    const std::span vertex_code{g_fullscreen_vs};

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
    m_chroma_shader = std::move(*chroma);
    return m_full_colour ? create_colour_shaders(device) : Status{};
}

Status Nv12Converter::create_colour_shaders(ID3D11Device& device) {
    const auto create_shader =
        [&device](std::span<const BYTE> code, ID3D11PixelShader** out) -> Status {
        const HRESULT result = device.CreatePixelShader(code.data(), code.size(), nullptr, out);
        if (FAILED(result)) {
            return std::unexpected{hresult_error("Creating a full-colour shader", result)};
        }
        return {};
    };
    if (auto status = create_shader(g_nv12_colour_even_rows_ps, m_even_row_shader.put()); !status) {
        return status;
    }
    if (auto status = create_shader(g_nv12_colour_odd_columns_ps, m_odd_column_shader.put());
        !status) {
        return status;
    }
    return create_shader(g_nv12_colour_odd_rows_ps, m_odd_row_shader.put());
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
    texture.Height =
        m_full_colour ? protocol::full_colour_coded_height(m_target.height) : m_target.height;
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
    // The rows between the two full-colour blocks are never drawn: keep them a flat grey.
    constexpr std::array k_grey{0.5F, 0.5F, 0.5F, 0.5F};
    m_context->ClearRenderTargetView(m_luma_target.get(), k_grey.data());
    m_context->ClearRenderTargetView(m_chroma_target.get(), k_grey.data());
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

    m_luma.draw(context, *m_luma_target.get());
    if (m_full_colour) {
        draw_full_colour(
            tap_offset(ratio_source_x, source_width), tap_offset(ratio_source_y, source_height)
        );
    } else {
        // One chroma value covers twice the source texels a luma value does.
        draw_pass(
            m_chroma_target.get(),
            m_chroma_shader.get(),
            tap_offset(k_chroma_subsampling * ratio_source_x, source_width),
            tap_offset(k_chroma_subsampling * ratio_source_y, source_height),
            0,
            m_target.width / 2U,
            m_target.height / 2U
        );
    }

    // Unbind so the next capture copy and the encoder never see these resources bound.
    const std::array<ID3D11ShaderResourceView*, 1> no_views{};
    context.PSSetShaderResources(0, 1, no_views.data());
    context.OMSetRenderTargets(0, nullptr, nullptr);
    return {};
}

void Nv12Converter::draw_full_colour(float tap_offset_x, float tap_offset_y) {
    const UINT width = m_target.width;
    const UINT height = m_target.height;
    const UINT colour_top = protocol::colour_offset(height);
    const auto pass = [this, tap_offset_x, tap_offset_y](
                          ID3D11RenderTargetView* target,
                          ID3D11PixelShader* shader,
                          UINT top,
                          UINT pass_width,
                          UINT pass_height
                      ) {
        draw_pass(target, shader, tap_offset_x, tap_offset_y, top, pass_width, pass_height);
    };
    pass(m_chroma_target.get(), m_even_row_shader.get(), 0, width / 2U, height / 2U);
    pass(m_chroma_target.get(), m_odd_row_shader.get(), colour_top / 2U, width / 2U, height / 2U);
    pass(m_luma_target.get(), m_odd_column_shader.get(), colour_top, width, height);
}

void Nv12Converter::draw_pass(
    ID3D11RenderTargetView* target,
    ID3D11PixelShader* shader,
    float tap_offset_x,
    float tap_offset_y,
    UINT top,
    UINT width,
    UINT height
) {
    const UvMapping mapping = uv_mapping(m_rotation);
    const SamplingConstants constants{
        .tap_offset = {tap_offset_x, tap_offset_y},
        .origin = mapping.origin,
        .axis_u = mapping.axis_u,
        .axis_v = mapping.axis_v,
        .picture_size = {static_cast<float>(m_target.width), static_cast<float>(m_target.height)},
        .colour_top = static_cast<float>(protocol::colour_offset(m_target.height)),
    };
    m_context->UpdateSubresource(m_constants.get(), 0, nullptr, &constants, 0, 0);
    const D3D11_VIEWPORT viewport{
        .TopLeftX = 0.0F,
        .TopLeftY = static_cast<float>(top),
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

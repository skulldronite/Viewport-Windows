#include "client/video/video_renderer.hpp"

#include <windows.h>

#include <d3d11.h>
#include <dxgi1_6.h>

#include <wil/com.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <utility>

#include "client/video/letterbox.hpp"
#include "client/video/video_decoder.hpp"
#include "client/video/video_device.hpp"
#include "common/error.hpp"

// Bytecode generated at build time by cmake/Shaders.cmake.
#include "g_fullscreen_vs.h"
#include "g_nv12_to_rgb_ps.h"

namespace viewport::client {

namespace {

constexpr UINT k_buffer_count = 2;
constexpr std::array k_black{0.0F, 0.0F, 0.0F, 1.0F};
/// Half a luma texel; the last chroma texel centre is a whole luma texel in from the edge.
constexpr float k_half_texel = 0.5F;

/// The viewport that draws the picture letterboxed in the window.
[[nodiscard]] D3D11_VIEWPORT letterbox(UINT window_w, UINT window_h, int picture_w, int picture_h) {
    const PictureRect rect = fit_picture(
        static_cast<float>(window_w),
        static_cast<float>(window_h),
        static_cast<float>(picture_w),
        static_cast<float>(picture_h)
    );
    return D3D11_VIEWPORT{
        .TopLeftX = rect.left,
        .TopLeftY = rect.top,
        .Width = rect.width,
        .Height = rect.height,
        .MinDepth = 0.0F,
        .MaxDepth = 1.0F,
    };
}

/// A QueryPerformanceCounter value in microseconds (the clock DXGI's statistics use).
[[nodiscard]] std::uint64_t qpc_microseconds(LONGLONG ticks) noexcept {
    static const LONGLONG k_frequency = [] {
        LARGE_INTEGER value{};
        QueryPerformanceFrequency(&value);
        return value.QuadPart;
    }();
    constexpr LONGLONG k_per_second = 1'000'000;
    if (k_frequency <= 0 || ticks < 0) {
        return 0;
    }
    return static_cast<std::uint64_t>(
        ((ticks / k_frequency) * k_per_second)
        + ((ticks % k_frequency) * k_per_second / k_frequency)
    );
}

[[nodiscard]] std::uint64_t qpc_now_microseconds() noexcept {
    LARGE_INTEGER now{};
    QueryPerformanceCounter(&now);
    return qpc_microseconds(now.QuadPart);
}

[[nodiscard]] bool allows_tearing(IDXGIFactory5& factory) noexcept {
    BOOL allowed = FALSE;
    return SUCCEEDED(factory.CheckFeatureSupport(
               DXGI_FEATURE_PRESENT_ALLOW_TEARING, &allowed, sizeof(allowed)
           ))
           && allowed != FALSE;
}

} // namespace

Result<std::unique_ptr<VideoRenderer>>
VideoRenderer::create(const VideoDevice& device, HWND window) {
    // Private constructor, so std::make_unique cannot be used.
    std::unique_ptr<VideoRenderer> renderer{new VideoRenderer{}};
    renderer->m_device = device.device;
    renderer->m_context = device.context;
    if (auto status = renderer->create_swap_chain(device, window); !status) {
        return std::unexpected{std::move(status.error())};
    }
    if (auto status = renderer->create_pipeline_state(); !status) {
        return std::unexpected{std::move(status.error())};
    }
    return renderer;
}

Status VideoRenderer::create_swap_chain(const VideoDevice& device, HWND window) {
    wil::com_ptr_nothrow<IDXGIFactory5> factory;
    if (const HRESULT result = CreateDXGIFactory2(0, IID_PPV_ARGS(factory.put())); FAILED(result)) {
        return std::unexpected{hresult_error("CreateDXGIFactory2", result)};
    }
    m_tearing_supported = allows_tearing(*factory);

    RECT client{};
    GetClientRect(window, &client);
    m_width = static_cast<UINT>(std::max(client.right - client.left, LONG{1}));
    m_height = static_cast<UINT>(std::max(client.bottom - client.top, LONG{1}));
    m_swap_flags = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;
    if (m_tearing_supported) {
        m_swap_flags |= static_cast<UINT>(DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING);
    }

    DXGI_SWAP_CHAIN_DESC1 description{};
    description.Width = m_width;
    description.Height = m_height;
    description.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    description.SampleDesc.Count = 1;
    description.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    description.BufferCount = k_buffer_count;
    description.Scaling = DXGI_SCALING_NONE;
    description.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    description.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
    description.Flags = m_swap_flags;

    wil::com_ptr_nothrow<IDXGISwapChain1> swap_chain;
    HRESULT result = factory->CreateSwapChainForHwnd(
        device.device.get(), window, &description, nullptr, nullptr, swap_chain.put()
    );
    if (FAILED(result)) {
        return std::unexpected{hresult_error("Creating the swap chain", result)};
    }
    factory->MakeWindowAssociation(window, DXGI_MWA_NO_ALT_ENTER);
    m_swap_chain = swap_chain.try_query<IDXGISwapChain2>();
    if (!m_swap_chain) {
        return make_unexpected(ErrorKind::Unsupported, "DXGI 1.3 is required");
    }
    result = m_swap_chain->SetMaximumFrameLatency(1);
    if (FAILED(result)) {
        return std::unexpected{hresult_error("Limiting frame latency", result)};
    }
    m_frame_ready.reset(m_swap_chain->GetFrameLatencyWaitableObject());
    return create_back_buffer_view();
}

Status VideoRenderer::create_pipeline_state() {
    const std::span vertex_code{g_fullscreen_vs};
    const std::span pixel_code{g_nv12_to_rgb_ps};
    HRESULT result = m_device->CreateVertexShader(
        vertex_code.data(), vertex_code.size(), nullptr, m_vertex_shader.put()
    );
    if (SUCCEEDED(result)) {
        result = m_device->CreatePixelShader(
            pixel_code.data(), pixel_code.size(), nullptr, m_pixel_shader.put()
        );
    }
    if (FAILED(result)) {
        return std::unexpected{hresult_error("Creating the display shaders", result)};
    }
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
    result = m_device->CreateSamplerState(&sampler, m_sampler.put());
    if (FAILED(result)) {
        return std::unexpected{hresult_error("Creating the display sampler", result)};
    }
    // D3D11 constant buffers are sized in whole 16-byte registers.
    static_assert(sizeof(PictureArea) % 16 == 0);
    D3D11_BUFFER_DESC constants{};
    constants.ByteWidth = sizeof(PictureArea);
    constants.Usage = D3D11_USAGE_DEFAULT;
    constants.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    result = m_device->CreateBuffer(&constants, nullptr, m_area_constants.put());
    if (FAILED(result)) {
        return std::unexpected{hresult_error("Creating the display constants", result)};
    }
    return {};
}

Status VideoRenderer::create_back_buffer_view() {
    wil::com_ptr_nothrow<ID3D11Texture2D> back_buffer;
    HRESULT result = m_swap_chain->GetBuffer(0, IID_PPV_ARGS(back_buffer.put()));
    if (SUCCEEDED(result)) {
        result = m_device->CreateRenderTargetView(back_buffer.get(), nullptr, m_back_buffer.put());
    }
    if (FAILED(result)) {
        return std::unexpected{hresult_error("Creating the back buffer view", result)};
    }
    return {};
}

bool VideoRenderer::wait_until_ready(std::chrono::milliseconds timeout) const noexcept {
    const auto wait =
        static_cast<DWORD>(std::max<std::chrono::milliseconds::rep>(timeout.count(), 0));
    return WaitForSingleObjectEx(m_frame_ready.get(), wait, TRUE) == WAIT_OBJECT_0;
}

Status VideoRenderer::resize(UINT width, UINT height) {
    width = std::max(width, 1U);
    height = std::max(height, 1U);
    if (width == m_width && height == m_height) {
        return {};
    }
    m_context->OMSetRenderTargets(0, nullptr, nullptr);
    m_back_buffer.reset();
    const HRESULT result =
        m_swap_chain->ResizeBuffers(0, width, height, DXGI_FORMAT_UNKNOWN, m_swap_flags);
    if (FAILED(result)) {
        return std::unexpected{hresult_error("Resizing the swap chain", result)};
    }
    m_width = width;
    m_height = height;
    return create_back_buffer_view();
}

Status VideoRenderer::bind_picture(const DecodedPicture& picture) {
    const auto key = std::make_pair(picture.texture, picture.slice);
    auto found = m_views.find(key);
    if (found == m_views.end()) {
        PlaneViews views;
        D3D11_TEXTURE2D_DESC texture{};
        picture.texture->GetDesc(&texture);
        views.texture_width = texture.Width;
        views.texture_height = texture.Height;
        D3D11_SHADER_RESOURCE_VIEW_DESC description{};
        description.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
        // NOLINTBEGIN(cppcoreguidelines-pro-type-union-access): D3D11's view description
        description.Texture2DArray = {
            .MostDetailedMip = 0,
            .MipLevels = 1,
            .FirstArraySlice = picture.slice,
            .ArraySize = 1,
        };
        // NOLINTEND(cppcoreguidelines-pro-type-union-access)
        description.Format = DXGI_FORMAT_R8_UNORM; // NV12 luma plane
        HRESULT result =
            m_device->CreateShaderResourceView(picture.texture, &description, views.luma.put());
        if (SUCCEEDED(result)) {
            description.Format = DXGI_FORMAT_R8G8_UNORM; // NV12 chroma plane
            result = m_device->CreateShaderResourceView(
                picture.texture, &description, views.chroma.put()
            );
        }
        if (FAILED(result)) {
            return std::unexpected{hresult_error("Viewing the decoded picture", result)};
        }
        found = m_views.emplace(key, std::move(views)).first;
    }
    const PlaneViews& views = found->second;
    set_picture_area(picture, views.texture_width, views.texture_height);
    const std::array planes{views.luma.get(), views.chroma.get()};
    m_context->PSSetShaderResources(0, static_cast<UINT>(planes.size()), planes.data());
    return {};
}

void VideoRenderer::set_picture_area(
    const DecodedPicture& picture, UINT texture_width, UINT texture_height
) {
    const auto width = static_cast<float>(std::max(texture_width, 1U));
    const auto height = static_cast<float>(std::max(texture_height, 1U));
    const auto picture_width = static_cast<float>(picture.width);
    const auto picture_height = static_cast<float>(picture.height);
    const PictureArea area{
        .uv_scale = {picture_width / width, picture_height / height},
        .luma_limit =
            {(picture_width - k_half_texel) / width, (picture_height - k_half_texel) / height},
        .chroma_limit = {(picture_width - 1.0F) / width, (picture_height - 1.0F) / height},
        .unused = {},
    };
    if (area != m_area) {
        m_context->UpdateSubresource(m_area_constants.get(), 0, nullptr, &area, 0, 0);
        m_area = area;
    }
    const std::array buffers{m_area_constants.get()};
    m_context->PSSetConstantBuffers(0, 1, buffers.data());
}

Status VideoRenderer::present(const DecodedPicture& picture) {
    if (picture.texture == nullptr || picture.width <= 0 || picture.height <= 0) {
        return make_unexpected(ErrorKind::InvalidArgument, "no picture to present");
    }
    if (auto bound = bind_picture(picture); !bound) {
        return bound;
    }
    ID3D11DeviceContext& context = *m_context;
    const std::array targets{m_back_buffer.get()};
    context.OMSetRenderTargets(1, targets.data(), nullptr);
    context.ClearRenderTargetView(m_back_buffer.get(), k_black.data());
    const D3D11_VIEWPORT viewport = letterbox(m_width, m_height, picture.width, picture.height);
    context.RSSetViewports(1, &viewport);
    context.IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context.IASetInputLayout(nullptr);
    context.VSSetShader(m_vertex_shader.get(), nullptr, 0);
    context.PSSetShader(m_pixel_shader.get(), nullptr, 0);
    const std::array samplers{m_sampler.get()};
    context.PSSetSamplers(0, 1, samplers.data());
    context.Draw(3, 0);

    const std::array<ID3D11ShaderResourceView*, 2> unbound{};
    context.PSSetShaderResources(0, static_cast<UINT>(unbound.size()), unbound.data());

    const UINT interval = m_low_latency ? 0U : 1U;
    const UINT flags = m_low_latency ? DXGI_PRESENT_ALLOW_TEARING : 0U;
    const HRESULT result = m_swap_chain->Present(interval, flags);
    if (FAILED(result)) {
        return std::unexpected{hresult_error("Presenting", result)};
    }
    UINT count = 0;
    if (SUCCEEDED(m_swap_chain->GetLastPresentCount(&count))) {
        m_presents.at(m_next_present) =
            PresentRecord{.count = count, .at_us = qpc_now_microseconds()};
        m_next_present = (m_next_present + 1) % m_presents.size();
    }
    return {};
}

DisplayTiming VideoRenderer::poll_display_timing() {
    DXGI_FRAME_STATISTICS statistics{};
    if (FAILED(m_swap_chain->GetFrameStatistics(&statistics))) {
        return DisplayTiming{.available = false, .present_to_screen_us = std::nullopt};
    }
    DisplayTiming timing{.available = true, .present_to_screen_us = std::nullopt};
    if (statistics.PresentCount == m_last_shown_count) {
        return timing; // nothing newly shown since the last poll
    }
    m_last_shown_count = statistics.PresentCount;
    const auto record = std::ranges::find_if(m_presents, [&statistics](const PresentRecord& entry) {
        return entry.count == statistics.PresentCount && entry.at_us != 0;
    });
    const std::uint64_t shown_us = qpc_microseconds(statistics.SyncQPCTime.QuadPart);
    if (record != m_presents.end() && shown_us >= record->at_us) {
        timing.present_to_screen_us = shown_us - record->at_us;
    }
    return timing;
}

} // namespace viewport::client

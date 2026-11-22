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
#include "common/log.hpp"

// Bytecode generated at build time by cmake/Shaders.cmake.
#include "g_fullscreen_vs.h"
#include "g_nv12_to_rgb_ps.h"

namespace viewport::client {

namespace {

constexpr UINT k_buffer_count = 2;

#ifdef VIEWPORT_DEBUG_BLT_PRESENT
/// Debugging build (see VIEWPORT_DEBUG_BLT_PRESENT): the legacy bit-block-transfer swap chain
/// instead of the flip model, to rule out an old driver's flip-model presentation.
constexpr bool k_blt_present = true;
#else
constexpr bool k_blt_present = false;
#endif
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
    if (k_blt_present) {
        m_tearing_supported = false;
        m_swap_flags = 0;
        description.Flags = 0;
        description.BufferCount = 1;
        description.Scaling = DXGI_SCALING_STRETCH;
        description.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
    }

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
    if (k_blt_present) {
        // No waitable object without the flip model: limit queued frames on the device instead.
        if (const auto dxgi = device.device.try_query<IDXGIDevice1>()) {
            dxgi->SetMaximumFrameLatency(1);
        }
        log::warning("presenting with the legacy blt swap chain (debugging build)");
        return create_back_buffer_view();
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
    if (!m_frame_ready) {
        return true; // legacy swap chain: Present itself waits for the device's frame latency
    }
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

Status VideoRenderer::prepare_copy(UINT width, UINT height) {
    if (m_copy.texture && m_copy.width == width && m_copy.height == height) {
        return {};
    }
    m_copy = {};
    D3D11_TEXTURE2D_DESC texture{};
    texture.Width = width;
    texture.Height = height;
    texture.MipLevels = 1;
    texture.ArraySize = 1;
    texture.Format = DXGI_FORMAT_NV12;
    texture.SampleDesc.Count = 1;
    texture.Usage = D3D11_USAGE_DEFAULT;
    texture.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    HRESULT result = m_device->CreateTexture2D(&texture, nullptr, m_copy.texture.put());
    if (FAILED(result)) {
        return std::unexpected{hresult_error("Creating the picture copy", result)};
    }
    D3D11_SHADER_RESOURCE_VIEW_DESC view{};
    view.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-union-access): D3D11's view description
    view.Texture2D = {.MostDetailedMip = 0, .MipLevels = 1};
    view.Format = DXGI_FORMAT_R8_UNORM; // NV12 luma plane
    result = m_device->CreateShaderResourceView(m_copy.texture.get(), &view, m_copy.luma.put());
    if (SUCCEEDED(result)) {
        view.Format = DXGI_FORMAT_R8G8_UNORM; // NV12 chroma plane
        result =
            m_device->CreateShaderResourceView(m_copy.texture.get(), &view, m_copy.chroma.put());
    }
    if (FAILED(result)) {
        m_copy = {};
        return std::unexpected{hresult_error("Viewing the picture copy", result)};
    }
    m_copy.width = width;
    m_copy.height = height;
    return {};
}

Status VideoRenderer::bind_picture(const DecodedPicture& picture) {
    if (picture.cpu) {
        auto uploaded =
            m_upload.upload(*m_device, *m_context, *picture.cpu, picture.width, picture.height);
        if (!uploaded) {
            return uploaded;
        }
        const auto width = static_cast<UINT>(picture.width);
        const auto height = static_cast<UINT>(picture.height);
        set_picture_area(picture, width, height);
        m_planes = {m_upload.luma(), m_upload.chroma()};
        m_context->PSSetShaderResources(0, static_cast<UINT>(m_planes.size()), m_planes.data());
        return {};
    }
    D3D11_TEXTURE2D_DESC source{};
    picture.texture->GetDesc(&source);
    if (auto prepared = prepare_copy(source.Width, source.Height); !prepared) {
        return prepared;
    }
    // In D3D11 one slice of a planar (NV12) texture is a single subresource: both planes copy.
    m_context->CopySubresourceRegion(
        m_copy.texture.get(),
        0,
        0,
        0,
        0,
        picture.texture,
        D3D11CalcSubresource(0, picture.slice, source.MipLevels),
        nullptr
    );
    set_picture_area(picture, source.Width, source.Height);
    m_planes = {m_copy.luma.get(), m_copy.chroma.get()};
    m_context->PSSetShaderResources(0, static_cast<UINT>(m_planes.size()), m_planes.data());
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
    const bool has_data = picture.texture != nullptr || picture.cpu.has_value();
    if (!has_data || picture.width <= 0 || picture.height <= 0) {
        return make_unexpected(ErrorKind::InvalidArgument, "no picture to present");
    }
    if (auto bound = bind_picture(picture); !bound) {
        return bound;
    }
    m_shown_width = picture.width;
    m_shown_height = picture.height;
    return draw_and_present();
}

Status VideoRenderer::present_again() {
    if (m_planes.front() == nullptr || m_shown_width <= 0 || m_shown_height <= 0) {
        return {}; // nothing shown yet
    }
    m_context->PSSetShaderResources(0, static_cast<UINT>(m_planes.size()), m_planes.data());
    const std::array buffers{m_area_constants.get()};
    m_context->PSSetConstantBuffers(0, 1, buffers.data());
    return draw_and_present();
}

Status VideoRenderer::draw_and_present() {
    ID3D11DeviceContext& context = *m_context;
    const std::array targets{m_back_buffer.get()};
    context.OMSetRenderTargets(1, targets.data(), nullptr);
    context.ClearRenderTargetView(m_back_buffer.get(), k_black.data());
    const D3D11_VIEWPORT viewport = letterbox(m_width, m_height, m_shown_width, m_shown_height);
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

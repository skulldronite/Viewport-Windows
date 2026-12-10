#include "host/video/frame_bridge.hpp"

#include <d3d11.h>

#include <wil/com.h>

#include <algorithm>
#include <cstddef>
#include <span>
#include <utility>

#include "common/error.hpp"
#include "host/video/gpu_device.hpp"

namespace viewport::host {

namespace {

[[nodiscard]] Result<wil::com_ptr_nothrow<ID3D11Texture2D>>
make_texture(ID3D11Device& device, const D3D11_TEXTURE2D_DESC& description) {
    wil::com_ptr_nothrow<ID3D11Texture2D> texture;
    if (const HRESULT result = device.CreateTexture2D(&description, nullptr, texture.put());
        FAILED(result)) {
        return std::unexpected{hresult_error("Creating a texture for the encoding chip", result)};
    }
    return texture;
}

/// An NV12 mapping as bytes: the luma rows, then the half-height chroma rows, same pitch.
[[nodiscard]] std::span<std::byte>
mapped_bytes(const D3D11_MAPPED_SUBRESOURCE& mapped, std::size_t height) noexcept {
    return {static_cast<std::byte*>(mapped.pData), std::size_t{mapped.RowPitch} * height * 3 / 2};
}

} // namespace

Result<FrameBridge>
FrameBridge::create(const GpuDevice& from, const GpuDevice& to, ID3D11Texture2D& source) {
    D3D11_TEXTURE2D_DESC description{};
    source.GetDesc(&description);
    if (description.Format != DXGI_FORMAT_NV12) {
        return make_unexpected(ErrorKind::InvalidArgument, "the frame bridge copies NV12 only");
    }
    FrameBridge bridge;
    bridge.m_from = from.context;
    bridge.m_to = to.context;
    bridge.m_source = &source;
    bridge.m_width = description.Width;
    bridge.m_height = description.Height;

    D3D11_TEXTURE2D_DESC output = description;
    output.MiscFlags = 0;
    D3D11_TEXTURE2D_DESC staging = description;
    staging.Usage = D3D11_USAGE_STAGING;
    staging.BindFlags = 0;
    staging.MiscFlags = 0;
    staging.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    auto read = make_texture(*from.device, staging);
    staging.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    auto write = make_texture(*to.device, staging);
    auto target = make_texture(*to.device, output);
    for (const auto* const made : {&read, &write, &target}) {
        if (!*made) {
            return std::unexpected{made->error()};
        }
    }
    bridge.m_read = std::move(*read);
    bridge.m_write = std::move(*write);
    bridge.m_output = std::move(*target);
    return bridge;
}

Status FrameBridge::copy() {
    m_from->CopyResource(m_read.get(), m_source.get());
    D3D11_MAPPED_SUBRESOURCE in{};
    if (const HRESULT result = m_from->Map(m_read.get(), 0, D3D11_MAP_READ, 0, &in);
        FAILED(result)) {
        return std::unexpected{hresult_error("Reading the frame from the capturing chip", result)};
    }
    D3D11_MAPPED_SUBRESOURCE out{};
    if (const HRESULT result = m_to->Map(m_write.get(), 0, D3D11_MAP_WRITE, 0, &out);
        FAILED(result)) {
        m_from->Unmap(m_read.get(), 0);
        return std::unexpected{hresult_error("Writing the frame to the encoding chip", result)};
    }
    const auto source = mapped_bytes(in, m_height);
    const auto target = mapped_bytes(out, m_height);
    const std::size_t rows = m_height * 3 / 2; // luma rows, then chroma rows
    for (std::size_t row = 0; row < rows; ++row) {
        std::ranges::copy(
            source.subspan(row * in.RowPitch, m_width), target.subspan(row * out.RowPitch).begin()
        );
    }
    m_to->Unmap(m_write.get(), 0);
    m_from->Unmap(m_read.get(), 0);
    m_to->CopyResource(m_output.get(), m_write.get());
    return {};
}

} // namespace viewport::host

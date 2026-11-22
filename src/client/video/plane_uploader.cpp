#include "client/video/plane_uploader.hpp"

#include <d3d11.h>

#include <cstddef>
#include <cstdint>
#include <cstring>

#include "common/error.hpp"

namespace viewport::client {

namespace {

/// Creates a dynamic (CPU-writable) texture and a shader view of it.
[[nodiscard]] Status create_plane(
    ID3D11Device& device,
    UINT width,
    UINT height,
    DXGI_FORMAT format,
    wil::com_ptr_nothrow<ID3D11Texture2D>& texture,
    wil::com_ptr_nothrow<ID3D11ShaderResourceView>& view
) {
    D3D11_TEXTURE2D_DESC description{};
    description.Width = width;
    description.Height = height;
    description.MipLevels = 1;
    description.ArraySize = 1;
    description.Format = format;
    description.SampleDesc.Count = 1;
    description.Usage = D3D11_USAGE_DYNAMIC;
    description.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    description.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    HRESULT result = device.CreateTexture2D(&description, nullptr, texture.put());
    if (SUCCEEDED(result)) {
        result = device.CreateShaderResourceView(texture.get(), nullptr, view.put());
    }
    if (FAILED(result)) {
        return std::unexpected{hresult_error("Creating a picture plane", result)};
    }
    return {};
}

} // namespace

Status PlaneUploader::prepare(ID3D11Device& device, int width, int height) {
    if (m_luma && width == m_width && height == m_height) {
        return {};
    }
    m_luma_view.reset();
    m_chroma_view.reset();
    m_luma.reset();
    m_chroma.reset();
    const auto luma_width = static_cast<UINT>(width);
    const auto luma_height = static_cast<UINT>(height);
    if (auto made = create_plane(
            device, luma_width, luma_height, DXGI_FORMAT_R8_UNORM, m_luma, m_luma_view
        );
        !made) {
        return made;
    }
    if (auto made = create_plane(
            device,
            (luma_width + 1) / 2,
            (luma_height + 1) / 2,
            DXGI_FORMAT_R8G8_UNORM,
            m_chroma,
            m_chroma_view
        );
        !made) {
        return made;
    }
    m_width = width;
    m_height = height;
    return {};
}

Status PlaneUploader::upload(
    ID3D11Device& device,
    ID3D11DeviceContext& context,
    const CpuPlanes& planes,
    int width,
    int height
) {
    if (planes.y == nullptr || planes.u == nullptr || planes.v == nullptr || width <= 0
        || height <= 0) {
        return make_unexpected(ErrorKind::InvalidArgument, "no picture planes to upload");
    }
    if (auto prepared = prepare(device, width, height); !prepared) {
        return prepared;
    }
    const auto rows = static_cast<std::size_t>(height);
    const auto columns = static_cast<std::size_t>(width);
    const std::size_t chroma_rows = (rows + 1) / 2;
    const std::size_t chroma_columns = (columns + 1) / 2;

    D3D11_MAPPED_SUBRESOURCE mapped{};
    HRESULT result = context.Map(m_luma.get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped);
    if (FAILED(result)) {
        return std::unexpected{hresult_error("Uploading the luma plane", result)};
    }
    // The decoder's planes and the mapped texture are C arrays of rows with their own strides.
    // NOLINTBEGIN(cppcoreguidelines-pro-bounds-pointer-arithmetic)
    auto* destination = static_cast<std::uint8_t*>(mapped.pData);
    for (std::size_t row = 0; row < rows; ++row) {
        std::memcpy(
            destination + (row * mapped.RowPitch),
            planes.y + (row * static_cast<std::size_t>(planes.y_stride)),
            columns
        );
    }
    context.Unmap(m_luma.get(), 0);

    result = context.Map(m_chroma.get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped);
    if (FAILED(result)) {
        return std::unexpected{hresult_error("Uploading the chroma plane", result)};
    }
    destination = static_cast<std::uint8_t*>(mapped.pData);
    for (std::size_t row = 0; row < chroma_rows; ++row) {
        std::uint8_t* out = destination + (row * mapped.RowPitch);
        const std::uint8_t* u = planes.u + (row * static_cast<std::size_t>(planes.u_stride));
        const std::uint8_t* v = planes.v + (row * static_cast<std::size_t>(planes.v_stride));
        for (std::size_t column = 0; column < chroma_columns; ++column) {
            out[2 * column] = u[column];
            out[(2 * column) + 1] = v[column];
        }
    }
    // NOLINTEND(cppcoreguidelines-pro-bounds-pointer-arithmetic)
    context.Unmap(m_chroma.get(), 0);
    return {};
}

} // namespace viewport::client

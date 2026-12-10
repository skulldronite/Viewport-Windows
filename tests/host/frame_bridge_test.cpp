// Two separate Direct3D devices on the primary chip stand in for two chips: the copy goes through
// the processor either way, and no other chip is touched.

#include "host/video/frame_bridge.hpp"

#include <d3d11.h>

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include <wil/com.h>

#include "host/video/gpu_device.hpp"

namespace viewport::host {
namespace {

constexpr std::uint32_t k_width = 64;
constexpr std::uint32_t k_height = 32;

[[nodiscard]] D3D11_TEXTURE2D_DESC nv12(D3D11_USAGE usage, UINT bind, UINT cpu) {
    D3D11_TEXTURE2D_DESC description{};
    description.Width = k_width;
    description.Height = k_height;
    description.MipLevels = 1;
    description.ArraySize = 1;
    description.Format = DXGI_FORMAT_NV12;
    description.SampleDesc.Count = 1;
    description.Usage = usage;
    description.BindFlags = bind;
    description.CPUAccessFlags = cpu;
    return description;
}

/// Reads an NV12 texture back as tightly packed bytes.
[[nodiscard]] std::vector<std::byte> read_back(const GpuDevice& gpu, ID3D11Texture2D& texture) {
    const auto description = nv12(D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ);
    wil::com_ptr_nothrow<ID3D11Texture2D> staging;
    EXPECT_TRUE(SUCCEEDED(gpu.device->CreateTexture2D(&description, nullptr, staging.put())));
    gpu.context->CopyResource(staging.get(), &texture);
    D3D11_MAPPED_SUBRESOURCE mapped{};
    EXPECT_TRUE(SUCCEEDED(gpu.context->Map(staging.get(), 0, D3D11_MAP_READ, 0, &mapped)));
    const std::span bytes{
        static_cast<const std::byte*>(mapped.pData), std::size_t{mapped.RowPitch} * k_height * 3 / 2
    };
    std::vector<std::byte> packed;
    for (std::size_t row = 0; row < std::size_t{k_height} * 3 / 2; ++row) {
        const auto line = bytes.subspan(row * mapped.RowPitch, k_width);
        packed.insert(packed.end(), line.begin(), line.end());
    }
    gpu.context->Unmap(staging.get(), 0);
    return packed;
}

TEST(FrameBridgeTest, CopiesAnNv12PictureToAnotherDevice) {
    auto primary = find_primary_output();
    ASSERT_TRUE(primary.has_value()) << primary.error().describe();
    const auto from = create_device_on(*primary->adapter);
    const auto to = create_device_on(*primary->adapter);
    ASSERT_TRUE(from.has_value() && to.has_value());

    std::vector<std::byte> pattern(std::size_t{k_width} * k_height * 3 / 2);
    for (std::size_t index = 0; index < pattern.size(); ++index) {
        pattern.at(index) = static_cast<std::byte>(index * 7);
    }
    const auto description = nv12(D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET, 0);
    const D3D11_SUBRESOURCE_DATA data{.pSysMem = pattern.data(), .SysMemPitch = k_width};
    wil::com_ptr_nothrow<ID3D11Texture2D> source;
    ASSERT_TRUE(SUCCEEDED(from->device->CreateTexture2D(&description, &data, source.put())));

    auto bridge = FrameBridge::create(*from, *to, *source);
    ASSERT_TRUE(bridge.has_value()) << bridge.error().describe();
    ASSERT_TRUE(bridge->copy().has_value());
    EXPECT_EQ(read_back(*to, *bridge->output()), pattern);
}

TEST(FrameBridgeTest, RefusesFormatsOtherThanNv12) {
    auto primary = find_primary_output();
    ASSERT_TRUE(primary.has_value());
    const auto gpu = create_device_on(*primary->adapter);
    ASSERT_TRUE(gpu.has_value());
    auto description = nv12(D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET, 0);
    description.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    wil::com_ptr_nothrow<ID3D11Texture2D> source;
    ASSERT_TRUE(SUCCEEDED(gpu->device->CreateTexture2D(&description, nullptr, source.put())));
    EXPECT_FALSE(FrameBridge::create(*gpu, *gpu, *source).has_value());
}

} // namespace
} // namespace viewport::host

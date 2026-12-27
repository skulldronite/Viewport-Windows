// GPU test: every chroma sample of a full-colour frame must be where protocol/full_colour.hpp
// says. Skips itself on machines without a usable graphics adapter.

#include <d3d11.h>

#include <wil/com.h>

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

#include "host/broker/stream_config.hpp"
#include "host/video/gpu_device.hpp"
#include "host/video/nv12_converter.hpp"
#include "protocol/full_colour.hpp"

namespace viewport::host {
namespace {

constexpr SourceSize k_size{.width = 64, .height = 24};
constexpr std::size_t k_coded_height = protocol::full_colour_coded_height(k_size.height);
constexpr std::size_t k_colour_top = protocol::colour_offset(k_size.height);

/// Red at (x, y): neighbours in every direction differ, so a misplaced sample shows.
[[nodiscard]] constexpr std::uint8_t red_at(std::size_t x, std::size_t y) {
    return static_cast<std::uint8_t>(((x * 37) + (y * 91)) % 256);
}

/// BT.709 limited-range Cr of a pixel that has only a red part.
[[nodiscard]] constexpr double cr_at(std::size_t x, std::size_t y) {
    constexpr double k_cr_per_red = 0.4392157;
    constexpr double k_cr_middle = 128.0;
    return k_cr_middle + (k_cr_per_red * red_at(x, y));
}

[[nodiscard]] std::vector<std::uint8_t> convert_to_bytes(const GpuDevice& gpu) {
    std::vector<std::uint32_t> pixels;
    for (std::size_t y = 0; y < k_size.height; ++y) {
        for (std::size_t x = 0; x < k_size.width; ++x) {
            constexpr std::uint32_t k_opaque = 0xFF00'0000U;
            pixels.push_back(k_opaque | (std::uint32_t{red_at(x, y)} << 16U)); // BGRA
        }
    }
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = k_size.width;
    desc.Height = k_size.height;
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    const D3D11_SUBRESOURCE_DATA data{
        .pSysMem = pixels.data(),
        .SysMemPitch = k_size.width * static_cast<UINT>(sizeof(std::uint32_t)),
        .SysMemSlicePitch = 0,
    };
    wil::com_ptr_nothrow<ID3D11Texture2D> source;
    EXPECT_TRUE(SUCCEEDED(gpu.device->CreateTexture2D(&desc, &data, source.put())));

    auto converter = Nv12Converter::create(gpu, k_size, k_size, Rotation::None, true);
    EXPECT_TRUE(converter.has_value());
    EXPECT_TRUE(converter->convert(*source).has_value());

    D3D11_TEXTURE2D_DESC output{};
    converter->output()->GetDesc(&output);
    EXPECT_EQ(output.Height, k_coded_height);
    output.Usage = D3D11_USAGE_STAGING;
    output.BindFlags = 0;
    output.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    wil::com_ptr_nothrow<ID3D11Texture2D> staging;
    EXPECT_TRUE(SUCCEEDED(gpu.device->CreateTexture2D(&output, nullptr, staging.put())));
    gpu.context->CopyResource(staging.get(), converter->output());

    D3D11_MAPPED_SUBRESOURCE mapped{};
    EXPECT_TRUE(SUCCEEDED(gpu.context->Map(staging.get(), 0, D3D11_MAP_READ, 0, &mapped)));
    const std::size_t pitch = mapped.RowPitch;
    const std::span bytes{
        static_cast<const std::uint8_t*>(mapped.pData), pitch * k_coded_height * 3 / 2
    };
    // Packed to one width per row, so the tests index without the driver's pitch.
    std::vector<std::uint8_t> packed;
    for (std::size_t row = 0; row < k_coded_height * 3 / 2; ++row) {
        const auto line = bytes.subspan(row * pitch, k_size.width);
        packed.insert(packed.end(), line.begin(), line.end());
    }
    gpu.context->Unmap(staging.get(), 0);
    return packed;
}

TEST(Nv12FullColourTest, EverySampleIsSentOnce) {
    auto gpu = create_device_for_primary_output();
    if (!gpu) {
        GTEST_SKIP() << "no graphics adapter";
    }
    const std::vector<std::uint8_t> frame = convert_to_bytes(*gpu);
    const auto luma = [&frame](std::size_t x, std::size_t y) {
        return int{frame.at((y * k_size.width) + x)};
    };
    // Cr is the second byte of each pair in the chroma plane.
    const auto plane_cr = [&frame](std::size_t x, std::size_t row) {
        return int{frame.at(((k_coded_height + row) * k_size.width) + (x * 2) + 1)};
    };
    constexpr std::size_t k_half_width = k_size.width / 2U;
    for (std::size_t y = 0; y < k_size.height; ++y) {
        for (std::size_t x = 0; x < k_size.width; ++x) {
            int sent = 0;
            if (x % 2 != 0) {
                sent = luma(k_half_width + (x / 2), k_colour_top + y);
            } else if (y % 2 != 0) {
                sent = plane_cr(x / 2, (k_colour_top / 2) + (y / 2));
            } else {
                sent = plane_cr(x / 2, y / 2);
            }
            EXPECT_NEAR(sent, cr_at(x, y), 1.0) << "pixel " << x << ", " << y;
        }
    }
}

} // namespace
} // namespace viewport::host

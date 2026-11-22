// GPU test: pushes solid colours through the real converter and reads the NV12 planes back.
// Skips itself on machines without a usable graphics adapter.

#include "host/video/nv12_converter.hpp"

#include <d3d11.h>

#include <wil/com.h>

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "host/broker/stream_config.hpp"
#include "host/video/gpu_device.hpp"

namespace viewport::host {
namespace {

struct Bgra {
    std::uint8_t b = 0;
    std::uint8_t g = 0;
    std::uint8_t r = 0;
    std::uint8_t a = 255;
};

struct Nv12Sample {
    int y = 0;
    int cb = 0;
    int cr = 0;
};

[[nodiscard]] wil::com_ptr_nothrow<ID3D11Texture2D>
solid_texture(ID3D11Device& device, SourceSize size, Bgra colour) {
    const std::vector<Bgra> pixels(std::size_t{size.width} * size.height, colour);
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = size.width;
    desc.Height = size.height;
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_DEFAULT;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    const D3D11_SUBRESOURCE_DATA data{
        .pSysMem = pixels.data(),
        .SysMemPitch = size.width * static_cast<UINT>(sizeof(Bgra)),
        .SysMemSlicePitch = 0,
    };
    wil::com_ptr_nothrow<ID3D11Texture2D> texture;
    EXPECT_TRUE(SUCCEEDED(device.CreateTexture2D(&desc, &data, texture.put())));
    return texture;
}

/// Reads the Y, Cb and Cr values at the centre of the converted frame.
[[nodiscard]] Nv12Sample read_centre(const GpuDevice& gpu, ID3D11Texture2D& nv12, SourceSize size) {
    D3D11_TEXTURE2D_DESC desc{};
    nv12.GetDesc(&desc);
    desc.Usage = D3D11_USAGE_STAGING;
    desc.BindFlags = 0;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    wil::com_ptr_nothrow<ID3D11Texture2D> staging;
    EXPECT_TRUE(SUCCEEDED(gpu.device->CreateTexture2D(&desc, nullptr, staging.put())));
    gpu.context->CopyResource(staging.get(), &nv12);

    D3D11_MAPPED_SUBRESOURCE mapped{};
    EXPECT_TRUE(SUCCEEDED(gpu.context->Map(staging.get(), 0, D3D11_MAP_READ, 0, &mapped)));
    // NV12 layout: `height` rows of luma, then height/2 rows of interleaved CbCr.
    const std::size_t pitch = mapped.RowPitch;
    const std::span mapped_bytes{
        static_cast<const std::uint8_t*>(mapped.pData), pitch * size.height * 3 / 2
    };
    const std::vector<std::uint8_t> bytes(mapped_bytes.begin(), mapped_bytes.end());
    const std::size_t x = size.width / 2U;
    const std::size_t y = size.height / 2U;
    const std::size_t chroma = (pitch * size.height) + (pitch * (y / 2)) + ((x / 2) * 2);
    const Nv12Sample sample{
        .y = bytes.at((y * pitch) + x),
        .cb = bytes.at(chroma),
        .cr = bytes.at(chroma + 1),
    };
    gpu.context->Unmap(staging.get(), 0);
    return sample;
}

class Nv12ConverterTest : public ::testing::TestWithParam<SourceSize> {
protected:
    void SetUp() override {
        auto gpu = create_device_for_primary_output();
        if (!gpu) {
            GTEST_SKIP() << "no graphics adapter: " << gpu.error().describe();
        }
        m_gpu = std::move(*gpu);
    }

    [[nodiscard]] Nv12Sample convert(Bgra colour) {
        constexpr SourceSize k_source{.width = 64, .height = 32};
        const SourceSize target = GetParam();
        auto converter = Nv12Converter::create(m_gpu, k_source, target);
        EXPECT_TRUE(converter.has_value());
        const auto source = solid_texture(*m_gpu.device, k_source, colour);
        EXPECT_TRUE(converter->convert(*source).has_value());
        return read_centre(m_gpu, *converter->output(), target);
    }

    GpuDevice m_gpu;
};

void expect_near(const Nv12Sample& actual, const Nv12Sample& expected) {
    EXPECT_NEAR(actual.y, expected.y, 1);
    EXPECT_NEAR(actual.cb, expected.cb, 1);
    EXPECT_NEAR(actual.cr, expected.cr, 1);
}

TEST_P(Nv12ConverterTest, WhiteIsLimitedRangeWhite) {
    expect_near(convert(Bgra{.b = 255, .g = 255, .r = 255}), {.y = 235, .cb = 128, .cr = 128});
}

TEST_P(Nv12ConverterTest, BlackIsLimitedRangeBlack) {
    expect_near(convert(Bgra{.b = 0, .g = 0, .r = 0}), {.y = 16, .cb = 128, .cr = 128});
}

TEST_P(Nv12ConverterTest, RedUsesBt709Coefficients) {
    expect_near(convert(Bgra{.b = 0, .g = 0, .r = 255}), {.y = 63, .cb = 102, .cr = 240});
}

TEST_P(Nv12ConverterTest, MidGreyStaysNeutral) {
    expect_near(convert(Bgra{.b = 128, .g = 128, .r = 128}), {.y = 126, .cb = 128, .cr = 128});
}

TEST(Nv12ConverterCreateTest, RejectsOddTargetDimensions) {
    auto gpu = create_device_for_primary_output();
    if (!gpu) {
        GTEST_SKIP() << "no graphics adapter";
    }
    EXPECT_FALSE(
        Nv12Converter::create(*gpu, {.width = 64, .height = 32}, {.width = 47, .height = 24})
    );
}

INSTANTIATE_TEST_SUITE_P(
    SameSizeAndScaled,
    Nv12ConverterTest,
    ::testing::Values(SourceSize{.width = 64, .height = 32}, SourceSize{.width = 48, .height = 24})
);

} // namespace
} // namespace viewport::host

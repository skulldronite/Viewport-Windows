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
#include <utility>
#include <vector>

#include "host/broker/stream_config.hpp"
#include "host/video/gpu_device.hpp"
#include "host/video/rotation.hpp"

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
texture_from(ID3D11Device& device, SourceSize size, const std::vector<Bgra>& pixels) {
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

[[nodiscard]] wil::com_ptr_nothrow<ID3D11Texture2D>
solid_texture(ID3D11Device& device, SourceSize size, Bgra colour) {
    return texture_from(
        device, size, std::vector<Bgra>(std::size_t{size.width} * size.height, colour)
    );
}

/// Reads the Y, Cb and Cr values at pixel (x, y) of the converted frame.
[[nodiscard]] Nv12Sample read_at(
    const GpuDevice& gpu, ID3D11Texture2D& nv12, SourceSize size, std::size_t x, std::size_t y
) {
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
    const std::size_t chroma = (pitch * size.height) + (pitch * (y / 2)) + ((x / 2) * 2);
    const Nv12Sample sample{
        .y = bytes.at((y * pitch) + x),
        .cb = bytes.at(chroma),
        .cr = bytes.at(chroma + 1),
    };
    gpu.context->Unmap(staging.get(), 0);
    return sample;
}

[[nodiscard]] Nv12Sample read_centre(const GpuDevice& gpu, ID3D11Texture2D& nv12, SourceSize size) {
    return read_at(gpu, nv12, size, size.width / 2U, size.height / 2U);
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

// --- Scaling ---------------------------------------------------------------------------------

/// The luma across the middle row of a white one-pixel column (at x = 32) on black, converted
/// from 64x32 to `target`, at output columns `at`.
void expect_line_luma(
    SourceSize target, const std::array<std::size_t, 3>& at, std::array<int, 3> luma
) {
    auto gpu = create_device_for_primary_output();
    if (!gpu) {
        GTEST_SKIP() << "no graphics adapter";
    }
    constexpr SourceSize k_source{.width = 64, .height = 32};
    std::vector<Bgra> pixels(std::size_t{k_source.width} * k_source.height, Bgra{});
    for (std::size_t row = 0; row < k_source.height; ++row) {
        pixels.at((row * k_source.width) + 32U) = Bgra{.b = 255, .g = 255, .r = 255};
    }
    auto converter = Nv12Converter::create(*gpu, k_source, target);
    ASSERT_TRUE(converter.has_value());
    const auto source = texture_from(*gpu->device, k_source, pixels);
    ASSERT_TRUE(converter->convert(*source).has_value());
    for (std::size_t index = 0; index < at.size(); ++index) {
        const Nv12Sample sample =
            read_at(*gpu, *converter->output(), target, at.at(index), target.height / 2U);
        EXPECT_NEAR(sample.y, luma.at(index), 1) << "column " << at.at(index);
    }
}

TEST(Nv12ConverterScalingTest, LumaIsCopiedExactlyAtTheSameSize) {
    expect_line_luma({.width = 64, .height = 32}, {31, 32, 33}, {16, 235, 16});
}

TEST(Nv12ConverterScalingTest, LumaIsShrunkWithACatmullRomFilter) {
    // Halved, the filter weighs the line 0.434, 0.113 and (negative, clipped) -0.012.
    expect_line_luma({.width = 32, .height = 16}, {16, 15, 14}, {111, 41, 16});
}
// --- Turned sources (rotated monitors, sideways panels) -------------------------------------

/// Quadrants of a test image, top-left, top-right, bottom-left, bottom-right.
enum class Quadrant : std::uint8_t {
    TopLeft,
    TopRight,
    BottomLeft,
    BottomRight,
};
using enum Quadrant;

/// A distinct grey per quadrant, and the limited-range luma each converts to.
constexpr std::array<std::uint8_t, 4> k_quadrant_grey{0, 255, 128, 64};
constexpr std::array<int, 4> k_quadrant_luma{16, 235, 126, 71};

[[nodiscard]] std::vector<Bgra> quadrant_image(SourceSize size) {
    std::vector<Bgra> pixels;
    pixels.reserve(std::size_t{size.width} * size.height);
    for (std::uint16_t y = 0; y < size.height; ++y) {
        for (std::uint16_t x = 0; x < size.width; ++x) {
            const bool right = x >= size.width / 2;
            const bool bottom = y >= size.height / 2;
            const std::uint8_t grey = k_quadrant_grey.at((bottom ? 2U : 0U) + (right ? 1U : 0U));
            pixels.push_back(Bgra{.b = grey, .g = grey, .r = grey});
        }
    }
    return pixels;
}

/// Converts a 64x32 desktop, delivered as a quadrant image turned by `rotation`, into an
/// upright `target` frame and checks which image quadrant ends up in each output quadrant
/// (`expected`, in Quadrant order).
void expect_quadrants(
    Rotation rotation,
    std::array<Quadrant, 4> expected,
    SourceSize target = {.width = 64, .height = 32}
) {
    auto gpu = create_device_for_primary_output();
    if (!gpu) {
        GTEST_SKIP() << "no graphics adapter";
    }
    const SourceSize image = image_size({.width = 64, .height = 32}, rotation);
    auto converter = Nv12Converter::create(*gpu, image, target, rotation);
    ASSERT_TRUE(converter.has_value());
    const auto source = texture_from(*gpu->device, image, quadrant_image(image));
    ASSERT_TRUE(converter->convert(*source).has_value());

    const std::size_t left = target.width / 4U;
    const std::size_t right = left * 3U;
    const std::size_t top = target.height / 4U;
    const std::size_t bottom = top * 3U;
    const auto centres = std::to_array<std::array<std::size_t, 2>>({
        {left, top},
        {right, top},
        {left, bottom},
        {right, bottom},
    });
    for (std::size_t quadrant = 0; quadrant < centres.size(); ++quadrant) {
        const auto [x, y] = centres.at(quadrant);
        const Nv12Sample sample = read_at(*gpu, *converter->output(), target, x, y);
        const auto from = std::to_underlying(expected.at(quadrant));
        EXPECT_NEAR(sample.y, k_quadrant_luma.at(from), 1) << "output quadrant " << quadrant;
    }
}

TEST(Nv12ConverterRotationTest, UnturnedImageStaysAsItIs) {
    expect_quadrants(Rotation::None, {TopLeft, TopRight, BottomLeft, BottomRight});
}

TEST(Nv12ConverterRotationTest, QuarterTurnImageIsTurnedUpright) {
    // Desktop pixel (x, y) of width W sits at image pixel (y, W - x).
    expect_quadrants(Rotation::Rotate90, {BottomLeft, TopLeft, BottomRight, TopRight});
}

TEST(Nv12ConverterRotationTest, HalfTurnImageIsTurnedUpright) {
    expect_quadrants(Rotation::Rotate180, {BottomRight, BottomLeft, TopRight, TopLeft});
}

TEST(Nv12ConverterRotationTest, ThreeQuarterTurnImageIsTurnedUpright) {
    expect_quadrants(Rotation::Rotate270, {TopRight, BottomRight, TopLeft, BottomLeft});
}

TEST(Nv12ConverterRotationTest, QuarterTurnImageIsScaledUpright) {
    expect_quadrants(
        Rotation::Rotate90,
        {BottomLeft, TopLeft, BottomRight, TopRight},
        {.width = 32, .height = 16}
    );
}

INSTANTIATE_TEST_SUITE_P(
    SameSizeAndScaled,
    Nv12ConverterTest,
    ::testing::Values(SourceSize{.width = 64, .height = 32}, SourceSize{.width = 48, .height = 24})
);

} // namespace
} // namespace viewport::host

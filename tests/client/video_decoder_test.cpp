// GPU round trip: the encoder of the primary monitor's chip (whoever made it) encodes a solid
// colour, the client's D3D11VA decoder decodes it, and the decoded NV12 samples must match the
// colour. Skips itself on machines without such an encoder or a hardware decoder.

#include "client/video/video_decoder.hpp"

#include <d3d11.h>

#include <wil/com.h>

#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <utility>

#include "client/video/video_device.hpp"
#include "host/broker/stream_config.hpp"
#include "host/video/encoder_choice.hpp"
#include "host/video/gpu_device.hpp"
#include "host/video/nv12_converter.hpp"
#include "host/video/video_encoder.hpp"
#include "protocol/control_messages.hpp"

namespace viewport::client {
namespace {

constexpr host::SourceSize k_size{.width = 640, .height = 360};
/// Solid orange, chosen so luma and both chroma channels are far from their neutral values.
constexpr std::array k_colour{1.0F, 0.5F, 0.0F, 1.0F};
/// Allowed difference in 8-bit code values after lossy coding of a flat picture.
constexpr int k_tolerance = 4;

struct Nv12Sample {
    int y = 0;
    int cb = 0;
    int cr = 0;
};

constexpr std::array k_black{0.0F, 0.0F, 0.0F, 1.0F};
constexpr std::array k_white{1.0F, 1.0F, 1.0F, 1.0F};
/// The ends of the range must survive: limited range would be 16 away.
constexpr int k_range_tolerance = 2;

/// BT.709 full range, as the host's converter and the client's shader use.
[[nodiscard]] Nv12Sample expected_sample(const std::array<float, 4>& colour) {
    const float red = colour.at(0);
    const float green = colour.at(1);
    const float blue = colour.at(2);
    const float luma = (0.2126F * red) + (0.7152F * green) + (0.0722F * blue);
    return Nv12Sample{
        .y = static_cast<int>(std::lround(255.0F * luma)),
        .cb = static_cast<int>(std::lround(128.0F + (255.0F * (blue - luma) / 1.8556F))),
        .cr = static_cast<int>(std::lround(128.0F + (255.0F * (red - luma) / 1.5748F))),
    };
}

class VideoDecoderTest : public ::testing::TestWithParam<protocol::Codec> {
protected:
    void SetUp() override {
        auto gpu = host::create_device_for_primary_output();
        if (!gpu) {
            GTEST_SKIP() << "no graphics adapter";
        }
        if (!host::probe_encoder(*gpu).support.supports(GetParam())) {
            GTEST_SKIP() << "the primary chip cannot encode this codec";
        }
        auto device = create_video_device();
        if (!device) {
            GTEST_SKIP() << device.error().describe();
        }
        const bool hevc = GetParam() == protocol::Codec::Hevc;
        if (hevc ? !device->decoders.hevc_main : !device->decoders.h264) {
            GTEST_SKIP() << "no hardware decoder for this codec";
        }
        m_gpu = std::move(*gpu);
        m_device = std::move(*device);
        prepare_encoder();
    }

    void prepare_encoder() {
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = k_size.width;
        desc.Height = k_size.height;
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_DEFAULT;
        desc.BindFlags = static_cast<UINT>(D3D11_BIND_SHADER_RESOURCE)
                         | static_cast<UINT>(D3D11_BIND_RENDER_TARGET);
        ASSERT_TRUE(SUCCEEDED(m_gpu.device->CreateTexture2D(&desc, nullptr, m_source.put())));
        auto converter = host::Nv12Converter::create(m_gpu, k_size, k_size);
        ASSERT_TRUE(converter.has_value()) << converter.error().describe();
        m_converter.emplace(std::move(*converter));
        paint(k_colour);

        const host::EncoderSettings settings{
            .codec = GetParam(),
            .width = k_size.width,
            .height = k_size.height,
            .frame_rate = 60,
            .bitrate_kbps = 10'000,
        };
        auto encoder = host::create_encoder(m_gpu, settings, *m_converter->output());
        ASSERT_TRUE(encoder.has_value()) << encoder.error().describe();
        m_encoder = std::move(*encoder);
    }

    /// Fills the source with `colour` and converts it into the encoder's input.
    void paint(const std::array<float, 4>& colour) {
        wil::com_ptr_nothrow<ID3D11RenderTargetView> target;
        ASSERT_TRUE(
            SUCCEEDED(m_gpu.device->CreateRenderTargetView(m_source.get(), nullptr, target.put()))
        );
        m_gpu.context->ClearRenderTargetView(target.get(), colour.data());
        ASSERT_TRUE(m_converter->convert(*m_source).has_value());
    }

    /// Copies the picture's top-left samples back to the CPU.
    [[nodiscard]] Nv12Sample read_back(const DecodedPicture& picture) const {
        D3D11_TEXTURE2D_DESC desc{};
        picture.texture->GetDesc(&desc);
        desc.ArraySize = 1;
        desc.Usage = D3D11_USAGE_STAGING;
        desc.BindFlags = 0;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        desc.MiscFlags = 0;
        wil::com_ptr_nothrow<ID3D11Texture2D> staging;
        EXPECT_TRUE(SUCCEEDED(m_device.device->CreateTexture2D(&desc, nullptr, staging.put())));
        if (!staging) {
            return {};
        }
        m_device.context->CopySubresourceRegion(
            staging.get(), 0, 0, 0, 0, picture.texture, picture.slice, nullptr
        );
        D3D11_MAPPED_SUBRESOURCE mapped{};
        EXPECT_TRUE(SUCCEEDED(m_device.context->Map(staging.get(), 0, D3D11_MAP_READ, 0, &mapped)));
        if (mapped.pData == nullptr) {
            return {};
        }
        // NV12: the luma plane, then interleaved Cb/Cr rows starting after desc.Height rows.
        const std::span bytes{
            static_cast<const std::uint8_t*>(mapped.pData),
            static_cast<std::size_t>(mapped.RowPitch) * desc.Height * 3 / 2
        };
        const std::size_t chroma = static_cast<std::size_t>(mapped.RowPitch) * desc.Height;
        const auto chroma_pair = bytes.subspan(chroma, 2);
        const Nv12Sample sample{
            .y = bytes.front(),
            .cb = chroma_pair.front(),
            .cr = chroma_pair.back(),
        };
        m_device.context->Unmap(staging.get(), 0);
        return sample;
    }

    host::GpuDevice m_gpu;
    VideoDevice m_device;
    wil::com_ptr_nothrow<ID3D11Texture2D> m_source;
    std::optional<host::Nv12Converter> m_converter;
    std::unique_ptr<host::VideoEncoder> m_encoder;
};

TEST_P(VideoDecoderTest, DecodesEveryFrameAtOnceWithTheRightColour) {
    auto decoder = VideoDecoder::create(GetParam(), m_device);
    ASSERT_TRUE(decoder.has_value()) << decoder.error().describe();

    const Nv12Sample expected = expected_sample(k_colour);
    constexpr int k_frames = 5;
    for (int index = 0; index < k_frames; ++index) {
        auto encoded = m_encoder->encode(index == 0);
        ASSERT_TRUE(encoded.has_value()) << encoded.error().describe();
        auto picture = (*decoder)->decode(encoded->data);
        ASSERT_TRUE(picture.has_value()) << picture.error().describe();
        // Low delay: each frame comes out of the decoder as soon as it goes in.
        ASSERT_TRUE(picture->has_value()) << "no picture for frame " << index;
        const DecodedPicture& decoded = **picture;
        EXPECT_EQ(decoded.width, k_size.width);
        EXPECT_EQ(decoded.height, k_size.height);

        const Nv12Sample sample = read_back(decoded);
        EXPECT_NEAR(sample.y, expected.y, k_tolerance) << "frame " << index;
        EXPECT_NEAR(sample.cb, expected.cb, k_tolerance) << "frame " << index;
        EXPECT_NEAR(sample.cr, expected.cr, k_tolerance) << "frame " << index;
    }
}

TEST_P(VideoDecoderTest, BlackAndWhiteStayAtTheEndsOfTheRange) {
    auto decoder = VideoDecoder::create(GetParam(), m_device);
    ASSERT_TRUE(decoder.has_value()) << decoder.error().describe();

    for (const auto& colour : {k_black, k_white}) {
        paint(colour);
        const Nv12Sample expected = expected_sample(colour);
        auto encoded = m_encoder->encode(true);
        ASSERT_TRUE(encoded.has_value()) << encoded.error().describe();
        auto picture = (*decoder)->decode(encoded->data);
        ASSERT_TRUE(picture.has_value()) << picture.error().describe();
        ASSERT_TRUE(picture->has_value());

        const Nv12Sample sample = read_back(**picture);
        EXPECT_NEAR(sample.y, expected.y, k_range_tolerance);
        EXPECT_NEAR(sample.cb, expected.cb, k_range_tolerance);
        EXPECT_NEAR(sample.cr, expected.cr, k_range_tolerance);
    }
}

TEST_P(VideoDecoderTest, RejectsGarbage) {
    auto decoder = VideoDecoder::create(GetParam(), m_device);
    ASSERT_TRUE(decoder.has_value()) << decoder.error().describe();
    // A start code followed by a forbidden-zero-bit violation and junk.
    const std::array<std::byte, 8> garbage{
        std::byte{0x00},
        std::byte{0x00},
        std::byte{0x01},
        std::byte{0xFF},
        std::byte{0xFF},
        std::byte{0xFF},
        std::byte{0xFF},
        std::byte{0xFF},
    };
    const auto picture = (*decoder)->decode(garbage);
    // Either an error or no picture; never a picture made from nothing.
    EXPECT_TRUE(!picture.has_value() || !picture->has_value());
}

INSTANTIATE_TEST_SUITE_P(
    Codecs, VideoDecoderTest, ::testing::Values(protocol::Codec::Hevc, protocol::Codec::H264)
);

} // namespace
} // namespace viewport::client

// GPU test: encodes real frames with NVENC and checks the bitstream's structure (NAL unit types).
// Skips itself on machines without an NVIDIA encoder.

#include "host/video/nvenc_encoder.hpp"

#include <d3d11.h>

#include <wil/com.h>

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <random>
#include <set>
#include <span>
#include <vector>

#include "host/broker/stream_config.hpp"
#include "host/video/gpu_device.hpp"
#include "host/video/nv12_converter.hpp"
#include "host/video/nvenc_library.hpp"
#include "protocol/control_messages.hpp"

namespace viewport::host {
namespace {

constexpr SourceSize k_size{.width = 640, .height = 360};

/// NAL unit types found after each Annex B start code.
[[nodiscard]] std::set<unsigned>
nal_types(const std::vector<std::byte>& stream, protocol::Codec codec) {
    std::set<unsigned> types;
    for (std::size_t index = 0; index + 3 < stream.size(); ++index) {
        const bool start = stream.at(index) == std::byte{0} && stream.at(index + 1) == std::byte{0}
                           && stream.at(index + 2) == std::byte{1};
        if (!start) {
            continue;
        }
        const auto header = std::to_integer<unsigned>(stream.at(index + 3));
        types.insert(codec == protocol::Codec::Hevc ? (header >> 1U) & 0x3FU : header & 0x1FU);
        index += 3;
    }
    return types;
}

/// The first H.264 SPS's max_num_ref_frames (ITU-T H.264 7.3.2.1.1), or -1 if not found.
[[nodiscard]] int h264_max_reference_frames(const std::vector<std::byte>& stream) {
    // Find the SPS (NAL type 7) and copy its payload without emulation-prevention bytes.
    std::vector<std::uint8_t> sps;
    for (std::size_t index = 0; index + 4 < stream.size() && sps.empty(); ++index) {
        const bool start = stream.at(index) == std::byte{0} && stream.at(index + 1) == std::byte{0}
                           && stream.at(index + 2) == std::byte{1};
        if (!start || (std::to_integer<unsigned>(stream.at(index + 3)) & 0x1FU) != 7U) {
            continue;
        }
        int zeros = 0;
        for (std::size_t at = index + 4; at < stream.size(); ++at) {
            const auto byte = std::to_integer<std::uint8_t>(stream.at(at));
            if (zeros >= 2 && byte <= 1U) {
                break; // the next start code
            }
            if (zeros < 2 || byte != 3U) {
                sps.push_back(byte);
            }
            zeros = byte == 0U ? zeros + 1 : 0;
        }
    }
    if (sps.empty()) {
        return -1;
    }
    std::size_t bit = 0;
    const auto read_bit = [&sps, &bit] {
        const unsigned value = (static_cast<unsigned>(sps.at(bit / 8)) >> (7U - (bit % 8))) & 1U;
        ++bit;
        return value;
    };
    const auto read_bits = [&read_bit](int count) {
        unsigned value = 0;
        for (int index = 0; index < count; ++index) {
            value = (value << 1U) | read_bit();
        }
        return value;
    };
    const auto read_ue = [&read_bit, &read_bits] {
        int zeros = 0;
        while (read_bit() == 0U) {
            ++zeros;
        }
        return (1U << static_cast<unsigned>(zeros)) - 1U + read_bits(zeros);
    };
    const unsigned profile = read_bits(8);
    read_bits(16); // constraint flags, level
    read_ue();     // seq_parameter_set_id
    if (profile == 100U) {
        EXPECT_EQ(read_ue(), 1U); // 4:2:0
        read_ue();                // bit depths
        read_ue();
        read_bit();                // qpprime_y_zero_transform_bypass_flag
        EXPECT_EQ(read_bit(), 0U); // no scaling matrices
    }
    read_ue(); // log2_max_frame_num_minus4
    const unsigned order_type = read_ue();
    if (order_type == 0U) {
        read_ue(); // log2_max_pic_order_cnt_lsb_minus4
    }
    EXPECT_NE(order_type, 1U); // not used by NVENC; not parsed here
    return static_cast<int>(read_ue());
}

class NvencEncoderTest : public ::testing::TestWithParam<protocol::Codec> {
protected:
    void SetUp() override {
        auto gpu = create_device_for_primary_output();
        if (!gpu) {
            GTEST_SKIP() << "no graphics adapter";
        }
        auto library = NvencLibrary::load();
        if (!library) {
            GTEST_SKIP() << library.error().describe();
        }
        m_gpu = std::move(*gpu);
        m_library = std::move(*library);

        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = k_size.width;
        desc.Height = k_size.height;
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_DEFAULT;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        ASSERT_TRUE(SUCCEEDED(m_gpu.device->CreateTexture2D(&desc, nullptr, m_source.put())));
        auto converter = Nv12Converter::create(m_gpu, k_size, k_size);
        ASSERT_TRUE(converter.has_value());
        m_converter.emplace(std::move(*converter));
        ASSERT_TRUE(m_converter->convert(*m_source).has_value());
    }

    [[nodiscard]] std::unique_ptr<NvencEncoder> make_encoder() {
        const EncoderSettings settings{
            .codec = GetParam(),
            .width = k_size.width,
            .height = k_size.height,
            .frame_rate = 60,
            .bitrate_kbps = 10'000,
        };
        auto encoder = NvencEncoder::create(m_library, m_gpu, settings, *m_converter->output());
        EXPECT_TRUE(encoder.has_value()) << encoder.error().describe();
        return encoder ? std::move(*encoder) : nullptr;
    }

    GpuDevice m_gpu;
    std::shared_ptr<const NvencLibrary> m_library;
    wil::com_ptr_nothrow<ID3D11Texture2D> m_source;
    std::optional<Nv12Converter> m_converter;
};

TEST_P(NvencEncoderTest, FirstFrameIsAKeyframeWithParameterSets) {
    const auto encoder = make_encoder();
    ASSERT_NE(encoder, nullptr);
    const auto frame = encoder->encode(true);
    ASSERT_TRUE(frame.has_value()) << frame.error().describe();
    EXPECT_TRUE(frame->keyframe);
    const auto types = nal_types(frame->data, GetParam());
    if (GetParam() == protocol::Codec::Hevc) {
        EXPECT_TRUE(
            types.contains(32U) && types.contains(33U) && types.contains(34U)
        );                                                       // VPS SPS PPS
        EXPECT_TRUE(types.contains(19U) || types.contains(20U)); // IDR
    } else {
        EXPECT_TRUE(types.contains(7U) && types.contains(8U)); // SPS PPS
        EXPECT_TRUE(types.contains(5U));                       // IDR
    }
}

TEST_P(NvencEncoderTest, FollowingFramesArePredictedAndSmall) {
    const auto encoder = make_encoder();
    ASSERT_NE(encoder, nullptr);
    const auto key = encoder->encode(true);
    const auto next = encoder->encode(false);
    ASSERT_TRUE(key.has_value() && next.has_value());
    EXPECT_FALSE(next->keyframe);
    EXPECT_LT(next->data.size(), key->data.size());
    const auto types = nal_types(next->data, GetParam());
    EXPECT_FALSE(types.contains(GetParam() == protocol::Codec::Hevc ? 32U : 7U)); // no headers
}

TEST_P(NvencEncoderTest, ABigChangeMayUseMoreThanOneFramesShare) {
    const auto encoder = make_encoder();
    ASSERT_NE(encoder, nullptr);
    ASSERT_TRUE(encoder->encode(true).has_value()); // a black picture
    ASSERT_TRUE(encoder->encode(false).has_value());

    // The whole picture turns into noise: far more detail than one frame's share can carry.
    std::vector<std::uint32_t> noise(std::size_t{k_size.width} * k_size.height);
    // NOLINTNEXTLINE(bugprone-random-generator-seed): a fixed seed keeps the test repeatable.
    std::mt19937 random{7};
    for (auto& pixel : noise) {
        pixel = random();
    }
    m_gpu.context->UpdateSubresource(
        m_source.get(), 0, nullptr, noise.data(), k_size.width * 4U, 0
    );
    ASSERT_TRUE(m_converter->convert(*m_source).has_value());
    const auto busy = encoder->encode(false);
    ASSERT_TRUE(busy.has_value());

    constexpr std::size_t k_one_frame_bytes = 10'000U * 1000U / 60U / 8U;
    EXPECT_GT(busy->data.size(), k_one_frame_bytes * 2);
    // NVENC treats the buffer as a target, not a hard limit: pure noise overshoots it a little.
    EXPECT_LE(busy->data.size() * 8U, std::size_t{vbv_buffer_bits(10'000, 60)} * 2U);
}

TEST_P(NvencEncoderTest, H264PredictsFromThePreviousFrameOnly) {
    if (GetParam() != protocol::Codec::H264) {
        GTEST_SKIP() << "H.264 only";
    }
    const auto encoder = make_encoder();
    ASSERT_NE(encoder, nullptr);
    const auto key = encoder->encode(true);
    ASSERT_TRUE(key.has_value());
    EXPECT_EQ(h264_max_reference_frames(key->data), 1);
}

TEST(NvencVbvTest, BufferIsSeveralFramesOfTheBitrate) {
    EXPECT_EQ(vbv_buffer_bits(11'300, 60), 11'300'000U * k_vbv_frames / 60U);
    EXPECT_EQ(vbv_buffer_bits(30'000, 30), 30'000'000U * k_vbv_frames / 30U);
}

TEST_P(NvencEncoderTest, KeyframesCanBeForcedMidStream) {
    const auto encoder = make_encoder();
    ASSERT_NE(encoder, nullptr);
    ASSERT_TRUE(encoder->encode(true).has_value());
    ASSERT_TRUE(encoder->encode(false).has_value());
    const auto forced = encoder->encode(true);
    ASSERT_TRUE(forced.has_value());
    EXPECT_TRUE(forced->keyframe);
}

INSTANTIATE_TEST_SUITE_P(
    Codecs, NvencEncoderTest, ::testing::Values(protocol::Codec::Hevc, protocol::Codec::H264)
);

} // namespace
} // namespace viewport::host

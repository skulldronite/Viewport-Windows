// Runs on the chip that drives this PC's primary monitor only. Other chips are never opened
// here: a test that would need them skips instead. The AMD and Intel encoders are tested
// directly only when VIEWPORT_TEST_AMF=1 or VIEWPORT_TEST_QSV=1 is set on a PC that has them.

#include "host/video/encoder_choice.hpp"

#include <windows.h>

#include <d3d11.h>

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <vector>

#include <wil/com.h>

#include "common/log.hpp"
#include "host/broker/stream_config.hpp"
#include "host/video/amf_encoder.hpp"
#include "host/video/gpu_device.hpp"
#include "host/video/qsv_encoder.hpp"
#include "host/video/video_encoder.hpp"
#include "protocol/control_messages.hpp"

namespace viewport::host {
namespace {

constexpr std::uint16_t k_width = 640;
constexpr std::uint16_t k_height = 360;

/// True if the environment variable `name` is "1".
[[nodiscard]] bool enabled(const wchar_t* name) {
    std::array<wchar_t, 4> value{};
    const DWORD length =
        GetEnvironmentVariableW(name, value.data(), static_cast<DWORD>(value.size()));
    return length == 1 && value.front() == L'1';
}

/// A mid-grey NV12 picture on `gpu`, usable as encoder input.
[[nodiscard]] wil::com_ptr_nothrow<ID3D11Texture2D> grey_picture(const GpuDevice& gpu) {
    D3D11_TEXTURE2D_DESC description{};
    description.Width = k_width;
    description.Height = k_height;
    description.MipLevels = 1;
    description.ArraySize = 1;
    description.Format = DXGI_FORMAT_NV12;
    description.SampleDesc.Count = 1;
    description.Usage = D3D11_USAGE_DEFAULT;
    description.BindFlags = D3D11_BIND_RENDER_TARGET;
    const std::vector<std::byte> pixels(std::size_t{k_width} * k_height * 3 / 2, std::byte{128});
    const D3D11_SUBRESOURCE_DATA data{.pSysMem = pixels.data(), .SysMemPitch = k_width};
    wil::com_ptr_nothrow<ID3D11Texture2D> texture;
    EXPECT_TRUE(SUCCEEDED(gpu.device->CreateTexture2D(&description, &data, texture.put())));
    return texture;
}

[[nodiscard]] EncoderSettings settings_for(protocol::Codec codec) {
    return EncoderSettings{
        .codec = codec,
        .width = k_width,
        .height = k_height,
        .frame_rate = 60,
        .bitrate_kbps = 5'000,
    };
}

/// Encodes a keyframe and a predicted frame and checks what comes out.
void expect_encodes(VideoEncoder& encoder) {
    const auto first = encoder.encode(true);
    ASSERT_TRUE(first.has_value()) << first.error().describe();
    EXPECT_TRUE(first->keyframe);
    EXPECT_FALSE(first->data.empty());
    const auto second = encoder.encode(false);
    ASSERT_TRUE(second.has_value()) << second.error().describe();
    EXPECT_FALSE(second->keyframe);
    EXPECT_LT(second->data.size(), first->data.size());
}

TEST(EncoderChoiceTest, VendorsAreRecognisedByPciId) {
    EXPECT_EQ(vendor_of(0x10DE), GpuVendor::Nvidia);
    EXPECT_EQ(vendor_of(0x1002), GpuVendor::Amd);
    EXPECT_EQ(vendor_of(0x8086), GpuVendor::Intel);
    EXPECT_EQ(vendor_of(0x1414), GpuVendor::Other); // Microsoft's software renderer
}

TEST(EncoderChoiceTest, SixthGenerationIntelStreamsH264Instead) {
    EXPECT_FALSE(streams_hevc_well(0x1916)); // HD 520 (ThinkPad i5-6300U)
    EXPECT_FALSE(streams_hevc_well(0x1912)); // HD 530
    EXPECT_TRUE(streams_hevc_well(0x5916));  // HD 620 (7th generation): dedicated HEVC
    EXPECT_TRUE(streams_hevc_well(0x9A49));  // Iris Xe (11th generation)
    EXPECT_TRUE(streams_hevc_well(0x0412));  // HD 4600: no HEVC at all, refused by the runtime
}

TEST(EncoderChoiceTest, ProbeNotesAreJoinedForTheLog) {
    EncoderProbe probe;
    probe.note("Quick Sync runtime: Media SDK, API 1.19");
    probe.note("HEVC refused (Quick Sync status -3: unsupported)");
    EXPECT_EQ(
        probe.notes,
        "Quick Sync runtime: Media SDK, API 1.19; HEVC refused (Quick Sync status -3: unsupported)"
    );
}

TEST(EncoderChoiceTest, ThePrimaryChipEncodesThroughTheCommonInterface) {
    const auto gpu = create_device_for_primary_output();
    ASSERT_TRUE(gpu.has_value()) << gpu.error().describe();
    const EncoderSupport support = probe_encoder(*gpu).support;
    if (!support.any()) {
        GTEST_SKIP() << gpu->adapter_name << " has no supported encoder";
    }
    const auto picture = grey_picture(*gpu);
    for (const auto codec : {protocol::Codec::H264, protocol::Codec::Hevc}) {
        if (!support.supports(codec)) {
            continue;
        }
        auto encoder = create_encoder(*gpu, settings_for(codec), *picture);
        ASSERT_TRUE(encoder.has_value()) << encoder.error().describe();
        expect_encodes(**encoder);
    }
}

TEST(EncoderChoiceTest, ThePrimaryChipKeepsTheWorkWhenItHasTheCodec) {
    const auto gpu = create_device_for_primary_output();
    ASSERT_TRUE(gpu.has_value()) << gpu.error().describe();
    const EncoderSupport support = probe_encoder(*gpu).support;
    if (!support.h264) {
        GTEST_SKIP() << "the primary chip cannot encode H.264; other chips stay untouched";
    }
    const auto route = find_route(*gpu, [](EncoderSupport offered) {
        return offered.h264 ? std::optional{protocol::Codec::H264} : std::nullopt;
    });
    ASSERT_TRUE(route.has_value()) << route.error().describe();
    EXPECT_EQ(route->codec, protocol::Codec::H264);
    EXPECT_FALSE(route->other.has_value());
}

TEST(EncoderChoiceTest, AmdEncoderOnRequest) {
    if (!enabled(L"VIEWPORT_TEST_AMF")) {
        GTEST_SKIP() << "set VIEWPORT_TEST_AMF=1 on a PC with an AMD chip";
    }
    const auto gpu = create_device_for_primary_output();
    ASSERT_TRUE(gpu.has_value());
    ASSERT_EQ(gpu->vendor, GpuVendor::Amd) << "the primary monitor must be on the AMD chip";
    const EncoderProbe probe = AmfEncoder::probe(*gpu);
    ASSERT_TRUE(probe.support.h264) << probe.notes;
    ASSERT_TRUE(probe.support.hevc) << probe.notes;
    const auto picture = grey_picture(*gpu);

    // The driver must accept every setting, at each of AMD's three presets.
    const auto logs = std::filesystem::temp_directory_path() / L"viewport-amf-test";
    std::filesystem::remove_all(logs);
    ASSERT_TRUE(log::start_file_logging(logs, L"amf").has_value());
    for (const auto codec : {protocol::Codec::H264, protocol::Codec::Hevc}) {
        for (const std::uint8_t effort : {std::uint8_t{1}, std::uint8_t{4}, std::uint8_t{7}}) {
            EncoderSettings settings = settings_for(codec);
            settings.effort = effort;
            auto encoder = AmfEncoder::create(*gpu, settings, *picture);
            ASSERT_TRUE(encoder.has_value()) << encoder.error().describe();
            expect_encodes(**encoder);
        }
    }
    log::stop_file_logging();
    if constexpr (log::k_enabled) {
        std::ifstream file{logs / L"amf.log"};
        const std::string text{std::istreambuf_iterator<char>{file}, {}};
        EXPECT_NE(text.find("encoder ready"), std::string::npos) << text;
        EXPECT_EQ(text.find("not applied"), std::string::npos) << text;
    }
    std::filesystem::remove_all(logs);
}

TEST(EncoderChoiceTest, IntelEncoderOnRequest) {
    if (!enabled(L"VIEWPORT_TEST_QSV")) {
        GTEST_SKIP() << "set VIEWPORT_TEST_QSV=1 on a PC with an Intel chip";
    }
    const auto gpu = create_device_for_primary_output();
    ASSERT_TRUE(gpu.has_value());
    ASSERT_EQ(gpu->vendor, GpuVendor::Intel) << "the primary monitor must be on the Intel chip";
    const EncoderProbe probe = QsvEncoder::probe(*gpu);
    ASSERT_TRUE(probe.support.h264) << probe.notes;
    const auto picture = grey_picture(*gpu);
    auto encoder = QsvEncoder::create(*gpu, settings_for(protocol::Codec::H264), *picture);
    ASSERT_TRUE(encoder.has_value()) << encoder.error().describe();
    expect_encodes(**encoder);
}

} // namespace
} // namespace viewport::host

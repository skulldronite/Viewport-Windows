#include "client/video/video_device.hpp"

#include <windows.h>

#include <d3d11.h>
#include <d3d11_4.h>
#include <dxgi1_6.h>

#include <wil/com.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <span>
#include <string>
#include <string_view>

#include "client/video/decoder_choice.hpp"
#include "common/error.hpp"
#include "common/log.hpp"
#include "common/text.hpp"

namespace viewport::client {

namespace {

#ifdef VIEWPORT_DEBUG_SOFTWARE_DECODE
/// Debugging build (see VIEWPORT_DEBUG_SOFTWARE_DECODE): decode on the processor on every GPU.
constexpr bool k_debug_software_decode = true;
#else
constexpr bool k_debug_software_decode = false;
#endif

[[nodiscard]] bool supports_nv12(ID3D11VideoDevice& video, const GUID& profile) {
    const UINT count = video.GetVideoDecoderProfileCount();
    for (UINT index = 0; index < count; ++index) {
        GUID candidate{};
        if (FAILED(video.GetVideoDecoderProfile(index, &candidate)) || candidate != profile) {
            continue;
        }
        BOOL supported = FALSE;
        return SUCCEEDED(video.CheckVideoDecoderFormat(&profile, DXGI_FORMAT_NV12, &supported))
               && supported != FALSE;
    }
    return false;
}

[[nodiscard]] std::string driver_version(IDXGIAdapter& adapter) {
    LARGE_INTEGER version{};
    if (FAILED(adapter.CheckInterfaceSupport(__uuidof(IDXGIDevice), &version))) {
        return "unknown";
    }
    constexpr unsigned k_part_bits = 16;
    constexpr std::uint64_t k_part_mask = 0xFFFFU;
    const auto raw = static_cast<std::uint64_t>(version.QuadPart);
    return std::format(
        "{}.{}.{}.{}",
        (raw >> (3 * k_part_bits)) & k_part_mask,
        (raw >> (2 * k_part_bits)) & k_part_mask,
        (raw >> k_part_bits) & k_part_mask,
        raw & k_part_mask
    );
}

/// Fills in which GPU `result.device` runs on: name, PCI IDs and driver version.
void describe_adapter(VideoDevice& result) {
    result.adapter_name = "unknown adapter";
    result.driver_version = "unknown";
    wil::com_ptr_nothrow<IDXGIDevice> dxgi;
    wil::com_ptr_nothrow<IDXGIAdapter> adapter;
    DXGI_ADAPTER_DESC description{};
    if (FAILED(result.device->QueryInterface(IID_PPV_ARGS(dxgi.put())))
        || FAILED(dxgi->GetAdapter(adapter.put())) || FAILED(adapter->GetDesc(&description))) {
        return;
    }
    const std::span name{description.Description};
    const auto end = std::ranges::find(name, L'\0');
    result.adapter_name =
        to_utf8(std::wstring_view{name.data(), static_cast<std::size_t>(end - name.begin())})
            .value_or("unknown adapter");
    result.vendor_id = description.VendorId;
    result.device_id = description.DeviceId;
    result.driver_version = driver_version(*adapter);
}

} // namespace

Result<VideoDevice> create_video_device() {
    constexpr std::array k_levels{D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
    constexpr UINT k_flags = static_cast<UINT>(D3D11_CREATE_DEVICE_BGRA_SUPPORT)
                             | static_cast<UINT>(D3D11_CREATE_DEVICE_VIDEO_SUPPORT);
    VideoDevice result;
    const HRESULT created = D3D11CreateDevice(
        nullptr,
        D3D_DRIVER_TYPE_HARDWARE,
        nullptr,
        k_flags,
        k_levels.data(),
        static_cast<UINT>(k_levels.size()),
        D3D11_SDK_VERSION,
        result.device.put(),
        nullptr,
        result.context.put()
    );
    if (FAILED(created)) {
        return std::unexpected{hresult_error("Creating the video device", created)};
    }

    // FFmpeg's decoder and our renderer share the immediate context; let D3D serialise access.
    if (const auto multithread = result.device.try_query<ID3D11Multithread>()) {
        multithread->SetMultithreadProtected(TRUE);
    }

    if (const auto video = result.device.try_query<ID3D11VideoDevice>()) {
        result.decoders.h264 = supports_nv12(*video, D3D11_DECODER_PROFILE_H264_VLD_NOFGT);
        result.decoders.hevc_main = supports_nv12(*video, D3D11_DECODER_PROFILE_HEVC_VLD_MAIN);
    }
    describe_adapter(result);
    result.decoder = choose_decoder(result.vendor_id, result.device_id);
    if (k_debug_software_decode) {
        result.decoder = DecoderChoice{
            .kind = DecoderKind::Software,
            .reason = "debugging build (VIEWPORT_DEBUG_SOFTWARE_DECODE)",
        };
    }
    log::info(
        "video device {} [{:04X}:{:04X}] (driver {}): H.264 decode {}, HEVC Main decode {}, "
        "decoding on the {}",
        result.adapter_name,
        result.vendor_id,
        result.device_id,
        result.driver_version,
        result.decoders.h264 ? "yes" : "no",
        result.decoders.hevc_main ? "yes" : "no",
        result.decoder.kind == DecoderKind::Software ? "processor" : "GPU"
    );
    if (!result.decoders.h264 && !result.decoders.hevc_main) {
        return make_unexpected(
            ErrorKind::Unsupported,
            "This PC's graphics hardware cannot decode H.264 or H.265 video."
        );
    }
    return result;
}

} // namespace viewport::client

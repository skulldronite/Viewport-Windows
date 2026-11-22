#include "host/video/gpu_device.hpp"

#include <windows.h>

#include <d3d11.h>
#include <dxgi1_6.h>

#include <wil/com.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include "common/error.hpp"
#include "common/log.hpp"
#include "common/text.hpp"

namespace viewport::host {

namespace {

struct OutputOnAdapter {
    wil::com_ptr_nothrow<IDXGIAdapter1> adapter;
    wil::com_ptr_nothrow<IDXGIOutput1> output;
};

/// Finds the adapter output showing the primary monitor.
[[nodiscard]] Result<OutputOnAdapter> find_primary_output() {
    wil::com_ptr_nothrow<IDXGIFactory1> factory;
    if (const HRESULT result = CreateDXGIFactory1(IID_PPV_ARGS(factory.put())); FAILED(result)) {
        return std::unexpected{hresult_error("CreateDXGIFactory1", result)};
    }
    const auto* const primary = MonitorFromPoint(POINT{.x = 0, .y = 0}, MONITOR_DEFAULTTOPRIMARY);

    wil::com_ptr_nothrow<IDXGIAdapter1> adapter;
    for (UINT adapter_index = 0; factory->EnumAdapters1(adapter_index, adapter.put()) == S_OK;
         ++adapter_index) {
        wil::com_ptr_nothrow<IDXGIOutput> output;
        for (UINT output_index = 0; adapter->EnumOutputs(output_index, output.put()) == S_OK;
             ++output_index) {
            DXGI_OUTPUT_DESC description{};
            if (SUCCEEDED(output->GetDesc(&description)) && description.Monitor == primary) {
                auto output1 = output.try_query<IDXGIOutput1>();
                if (!output1) {
                    return make_unexpected(ErrorKind::Unsupported, "DXGI 1.2 is not available");
                }
                return OutputOnAdapter{.adapter = std::move(adapter), .output = std::move(output1)};
            }
        }
    }
    return make_unexpected(
        ErrorKind::Unsupported, "No graphics adapter drives the primary monitor."
    );
}

[[nodiscard]] std::string adapter_name(IDXGIAdapter1& adapter) {
    DXGI_ADAPTER_DESC1 description{};
    if (FAILED(adapter.GetDesc1(&description))) {
        return "unknown adapter";
    }
    const std::span name{description.Description};
    const auto end = std::ranges::find(name, L'\0');
    const std::wstring_view text{name.data(), static_cast<std::size_t>(end - name.begin())};
    return to_utf8(text).value_or("unknown adapter");
}

} // namespace

Result<GpuDevice> create_device_for_primary_output() {
    auto found = find_primary_output();
    if (!found) {
        return std::unexpected{std::move(found.error())};
    }

    constexpr std::array k_levels{D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
    // D3D_DRIVER_TYPE_UNKNOWN is required when an explicit adapter is given.
    constexpr UINT k_flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
    GpuDevice gpu;
    const HRESULT result = D3D11CreateDevice(
        found->adapter.get(),
        D3D_DRIVER_TYPE_UNKNOWN,
        nullptr,
        k_flags,
        k_levels.data(),
        static_cast<UINT>(k_levels.size()),
        D3D11_SDK_VERSION,
        gpu.device.put(),
        nullptr,
        gpu.context.put()
    );
    if (FAILED(result)) {
        return std::unexpected{hresult_error("D3D11CreateDevice", result)};
    }
    gpu.output = std::move(found->output);
    gpu.adapter_name = adapter_name(*found->adapter);
    log::info("capturing on {}", gpu.adapter_name);
    return gpu;
}

} // namespace viewport::host

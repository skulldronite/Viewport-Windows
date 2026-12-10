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
#include <vector>

#include "common/error.hpp"
#include "common/log.hpp"
#include "common/text.hpp"

namespace viewport::host {

Result<PrimaryOutput> find_primary_output() {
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
                DXGI_ADAPTER_DESC1 adapter_description{};
                (void)adapter->GetDesc1(&adapter_description);
                return PrimaryOutput{
                    .adapter = std::move(adapter),
                    .output = std::move(output1),
                    .luid = adapter_description.AdapterLuid,
                };
            }
        }
    }
    return make_unexpected(
        ErrorKind::Unsupported, "No graphics adapter drives the primary monitor."
    );
}

namespace {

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
    auto gpu = create_device_on(*found->adapter);
    if (!gpu) {
        return std::unexpected{std::move(gpu.error())};
    }
    gpu->output = std::move(found->output);
    log::info("capturing on {}", gpu->adapter_name);
    return gpu;
}

std::vector<wil::com_ptr_nothrow<IDXGIAdapter1>> other_hardware_adapters(const LUID& excluded) {
    std::vector<wil::com_ptr_nothrow<IDXGIAdapter1>> adapters;
    wil::com_ptr_nothrow<IDXGIFactory1> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(factory.put())))) {
        return adapters;
    }
    for (UINT index = 0;; ++index) {
        wil::com_ptr_nothrow<IDXGIAdapter1> adapter;
        if (factory->EnumAdapters1(index, adapter.put()) != S_OK) {
            break;
        }
        DXGI_ADAPTER_DESC1 description{};
        if (FAILED(adapter->GetDesc1(&description))
            || (description.Flags & static_cast<UINT>(DXGI_ADAPTER_FLAG_SOFTWARE)) != 0
            || same_luid(description.AdapterLuid, excluded)) {
            continue;
        }
        adapters.push_back(std::move(adapter));
    }
    return adapters;
}

Result<GpuDevice> create_device_on(IDXGIAdapter1& adapter) {
    constexpr std::array k_levels{D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
    // D3D_DRIVER_TYPE_UNKNOWN is required when an explicit adapter is given.
    constexpr UINT k_flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
    GpuDevice gpu;
    const HRESULT result = D3D11CreateDevice(
        &adapter,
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
    DXGI_ADAPTER_DESC1 description{};
    if (SUCCEEDED(adapter.GetDesc1(&description))) {
        gpu.vendor = vendor_of(description.VendorId);
        gpu.device_id = description.DeviceId;
        gpu.luid = description.AdapterLuid;
    }
    gpu.adapter_name = adapter_name(adapter);
    return gpu;
}

} // namespace viewport::host

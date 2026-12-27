// The Direct3D 11 device used for capture, conversion and encoding.
//
// Capture uses the adapter that drives the primary monitor, so the desktop image never crosses
// between GPUs: capture, scaling and (usually) encoding work in the same video memory. Only when
// that chip cannot encode does another one get a device of its own (see encoder_choice.hpp).

#pragma once

#include <d3d11.h>
#include <dxgi1_6.h>

#include <wil/com.h>

#include <cstdint>
#include <string>
#include <vector>

#include "common/error.hpp"

namespace viewport::host {

enum class GpuVendor : std::uint8_t {
    Other,
    Nvidia,
    Amd,
    Intel,
};

inline constexpr std::uint32_t k_nvidia_vendor_id = 0x10DE;
inline constexpr std::uint32_t k_amd_vendor_id = 0x1002;
inline constexpr std::uint32_t k_intel_vendor_id = 0x8086;

/// The vendor behind a PCI vendor id (DXGI_ADAPTER_DESC1::VendorId).
[[nodiscard]] constexpr GpuVendor vendor_of(std::uint32_t pci_vendor_id) noexcept {
    switch (pci_vendor_id) {
        case k_nvidia_vendor_id:
            return GpuVendor::Nvidia;
        case k_amd_vendor_id:
            return GpuVendor::Amd;
        case k_intel_vendor_id:
            return GpuVendor::Intel;
        default:
            return GpuVendor::Other;
    }
}

struct GpuDevice {
    wil::com_ptr_nothrow<ID3D11Device> device;
    wil::com_ptr_nothrow<ID3D11DeviceContext> context;
    wil::com_ptr_nothrow<IDXGIOutput1> output; ///< The monitor being captured; empty if none.
    std::string adapter_name;                  ///< e.g. "NVIDIA GeForce RTX 2080 SUPER"
    GpuVendor vendor = GpuVendor::Other;
    std::uint32_t device_id = 0; ///< PCI device id: which chip of the vendor's.
    LUID luid{};                 ///< Identifies the adapter while the system runs.
};

[[nodiscard]] constexpr bool same_luid(const LUID& a, const LUID& b) noexcept {
    return a.LowPart == b.LowPart && a.HighPart == b.HighPart;
}

/// The primary monitor (the one with the taskbar's origin at 0,0) and the adapter driving it.
struct PrimaryOutput {
    wil::com_ptr_nothrow<IDXGIAdapter1> adapter;
    wil::com_ptr_nothrow<IDXGIOutput1> output;
    LUID luid{};
};

[[nodiscard]] Result<PrimaryOutput> find_primary_output();

/// Creates the device for the primary monitor.
[[nodiscard]] Result<GpuDevice> create_device_for_primary_output();

/// The hardware adapters other than the one identified by `excluded` (no software renderers).
[[nodiscard]] std::vector<wil::com_ptr_nothrow<IDXGIAdapter1>>
other_hardware_adapters(const LUID& excluded);

/// Creates a device on `adapter`, for encoding only (no output).
[[nodiscard]] Result<GpuDevice> create_device_on(IDXGIAdapter1& adapter);

} // namespace viewport::host

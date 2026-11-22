// Loads NVIDIA's encoder (nvEncodeAPI64.dll, installed with the display driver) and its function
// table. The DLL is loaded from System32 only, so a planted copy elsewhere is never used.

#pragma once

#include <windows.h>

#include <ffnvcodec/nvEncodeAPI.h>

#include <wil/resource.h>

#include <memory>
#include <string>

#include "common/error.hpp"

namespace viewport::host {

class NvencLibrary {
public:
    /// Loads the DLL and checks the driver supports the API version Viewport was built with.
    [[nodiscard]] static Result<std::shared_ptr<const NvencLibrary>> load();

    [[nodiscard]] const NV_ENCODE_API_FUNCTION_LIST& api() const noexcept { return m_api; }

    /// The driver's description of the last error on `session`.
    [[nodiscard]] std::string last_error(void* session) const;

    /// An Error for a failed NVENC call, including the driver's explanation when available.
    [[nodiscard]] Error error(const char* what, NVENCSTATUS status, void* session) const;

private:
    NvencLibrary() = default;

    wil::unique_hmodule m_module;
    NV_ENCODE_API_FUNCTION_LIST m_api{};
};

} // namespace viewport::host

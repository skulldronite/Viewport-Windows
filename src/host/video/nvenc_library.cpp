#include "host/video/nvenc_library.hpp"

#include <windows.h>

#include <ffnvcodec/nvEncodeAPI.h>

#include <wil/resource.h>

#include <cstdint>
#include <format>
#include <memory>
#include <string>

#include "common/error.hpp"
#include "common/log.hpp"

namespace viewport::host {

namespace {

using GetMaxSupportedVersion = NVENCSTATUS(NVENCAPI*)(std::uint32_t*);
using CreateInstance = NVENCSTATUS(NVENCAPI*)(NV_ENCODE_API_FUNCTION_LIST*);

// NvEncodeAPIGetMaxSupportedVersion reports (major << 4) | minor.
constexpr std::uint32_t k_minor_bits = 4;
constexpr std::uint32_t k_minor_mask = (1U << k_minor_bits) - 1U;
constexpr auto k_built_major = static_cast<std::uint32_t>(NVENCAPI_MAJOR_VERSION);
constexpr auto k_built_minor = static_cast<std::uint32_t>(NVENCAPI_MINOR_VERSION);

template <typename Function>
[[nodiscard]] Function find_export(HMODULE module, const char* name) noexcept {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): GetProcAddress idiom.
    return reinterpret_cast<Function>(GetProcAddress(module, name));
}

} // namespace

Result<std::shared_ptr<const NvencLibrary>> NvencLibrary::load() {
    // Private constructor, so std::make_shared cannot be used.
    std::shared_ptr<NvencLibrary> library{new NvencLibrary{}};
    library->m_module.reset(
        LoadLibraryExW(L"nvEncodeAPI64.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)
    );
    if (!library->m_module) {
        return make_unexpected(
            ErrorKind::Unsupported,
            "NVIDIA's video encoder is not available. An NVIDIA graphics card with a current "
            "driver is required."
        );
    }

    const auto get_version = find_export<GetMaxSupportedVersion>(
        library->m_module.get(), "NvEncodeAPIGetMaxSupportedVersion"
    );
    const auto create =
        find_export<CreateInstance>(library->m_module.get(), "NvEncodeAPICreateInstance");
    if (get_version == nullptr || create == nullptr) {
        return make_unexpected(ErrorKind::Unsupported, "nvEncodeAPI64.dll is missing exports");
    }

    std::uint32_t supported = 0;
    if (get_version(&supported) != NV_ENC_SUCCESS) {
        return make_unexpected(ErrorKind::Unsupported, "could not query the NVENC version");
    }
    constexpr std::uint32_t k_required = (k_built_major << k_minor_bits) | k_built_minor;
    if (supported < k_required) {
        return make_unexpected(
            ErrorKind::Unsupported,
            std::format(
                "The NVIDIA driver is too old (encoder API {}.{}, need {}.{}). Please update it.",
                supported >> k_minor_bits,
                supported & k_minor_mask,
                k_built_major,
                k_built_minor
            )
        );
    }

    library->m_api.version = NV_ENCODE_API_FUNCTION_LIST_VER;
    if (create(&library->m_api) != NV_ENC_SUCCESS) {
        return make_unexpected(ErrorKind::Unsupported, "could not load the NVENC functions");
    }
    log::info(
        "NVENC loaded (driver supports API {}.{})",
        supported >> k_minor_bits,
        supported & k_minor_mask
    );
    return std::shared_ptr<const NvencLibrary>{std::move(library)};
}

std::string NvencLibrary::last_error(void* session) const {
    if (session == nullptr || m_api.nvEncGetLastErrorString == nullptr) {
        return {};
    }
    const char* text = m_api.nvEncGetLastErrorString(session);
    return text != nullptr ? std::string{text} : std::string{};
}

Error NvencLibrary::error(const char* what, NVENCSTATUS status, void* session) const {
    const std::string detail = last_error(session);
    return Error{
        ErrorKind::Internal,
        detail.empty() ? std::format("{} failed", what)
                       : std::format("{} failed: {}", what, detail),
        static_cast<std::int64_t>(status),
    };
}

} // namespace viewport::host

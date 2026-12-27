#include "host/display/display_scale.hpp"

#include <windows.h>

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

namespace viewport::host {

namespace {

// The undocumented request numbers.
constexpr std::int32_t k_get_scale_request = -3;
constexpr std::int32_t k_set_scale_request = -4;

struct GetScalePacket {
    explicit GetScalePacket(const DISPLAYCONFIG_DEVICE_INFO_HEADER& request) noexcept
        : header{request} {}

    DISPLAYCONFIG_DEVICE_INFO_HEADER header;
    std::int32_t minimum{};
    std::int32_t current{};
    std::int32_t maximum{};
};

struct SetScalePacket {
    SetScalePacket(const DISPLAYCONFIG_DEVICE_INFO_HEADER& request, std::int32_t step) noexcept
        : header{request}, relative{step} {}

    DISPLAYCONFIG_DEVICE_INFO_HEADER header;
    std::int32_t relative{};
};

/// Where DisplayConfig knows a display from.
struct SourceId {
    LUID adapter{};
    UINT32 id = 0;
};

[[nodiscard]] DISPLAYCONFIG_DEVICE_INFO_HEADER
header_for(std::int32_t request, std::size_t size, const SourceId& source) noexcept {
    return DISPLAYCONFIG_DEVICE_INFO_HEADER{
        .type = std::bit_cast<DISPLAYCONFIG_DEVICE_INFO_TYPE>(request),
        .size = static_cast<UINT32>(size),
        .adapterId = source.adapter,
        .id = source.id,
    };
}

[[nodiscard]] Result<SourceId> find_source(std::wstring_view device) {
    UINT32 path_count = 0;
    UINT32 mode_count = 0;
    LONG result = GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &path_count, &mode_count);
    if (result != ERROR_SUCCESS) {
        return std::unexpected{win32_error("Counting the displays", static_cast<DWORD>(result))};
    }
    std::vector<DISPLAYCONFIG_PATH_INFO> paths(path_count);
    std::vector<DISPLAYCONFIG_MODE_INFO> modes(mode_count);
    result = QueryDisplayConfig(
        QDC_ONLY_ACTIVE_PATHS, &path_count, paths.data(), &mode_count, modes.data(), nullptr
    );
    if (result != ERROR_SUCCESS) {
        return std::unexpected{win32_error("Listing the displays", static_cast<DWORD>(result))};
    }
    paths.resize(path_count);
    for (const auto& path : paths) {
        DISPLAYCONFIG_SOURCE_DEVICE_NAME name{
            .header =
                {
                    .type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME,
                    .size = sizeof(DISPLAYCONFIG_SOURCE_DEVICE_NAME),
                    .adapterId = path.sourceInfo.adapterId,
                    .id = path.sourceInfo.id,
                },
            .viewGdiDeviceName = {},
        };
        if (DisplayConfigGetDeviceInfo(&name.header) == ERROR_SUCCESS
            && device == std::wstring_view{&name.viewGdiDeviceName[0]}) {
            return SourceId{.adapter = path.sourceInfo.adapterId, .id = path.sourceInfo.id};
        }
    }
    return make_unexpected(ErrorKind::Unsupported, "The display's zoom setting was not found.");
}

[[nodiscard]] Result<ScaleSteps> read_steps(const SourceId& source) {
    GetScalePacket packet{header_for(k_get_scale_request, sizeof(GetScalePacket), source)};
    if (const LONG result = DisplayConfigGetDeviceInfo(&packet.header); result != ERROR_SUCCESS) {
        return std::unexpected{win32_error("Reading the zoom", static_cast<DWORD>(result))};
    }
    return ScaleSteps{
        .minimum = packet.minimum,
        .current = packet.current,
        .maximum = packet.maximum,
    };
}

/// Where the recommended level is in k_scale_percents; std::nullopt if the steps do not fit.
[[nodiscard]] std::optional<std::int32_t> recommended_index(const ScaleSteps& steps) noexcept {
    constexpr auto k_count = static_cast<std::int32_t>(k_scale_percents.size());
    if (steps.minimum > 0 || steps.minimum <= -k_count || steps.maximum < steps.minimum) {
        return std::nullopt;
    }
    return -steps.minimum;
}

} // namespace

std::optional<std::uint16_t> current_percent(const ScaleSteps& steps) noexcept {
    const auto recommended = recommended_index(steps);
    if (!recommended) {
        return std::nullopt;
    }
    const std::int32_t index =
        *recommended + std::clamp(steps.current, steps.minimum, steps.maximum);
    if (index < 0 || std::cmp_greater_equal(index, k_scale_percents.size())) {
        return std::nullopt;
    }
    return k_scale_percents.at(static_cast<std::size_t>(index));
}

std::optional<std::int32_t> relative_step(const ScaleSteps& steps, std::uint16_t percent) noexcept {
    const auto recommended = recommended_index(steps);
    if (!recommended) {
        return std::nullopt;
    }
    const auto nearest =
        std::ranges::min_element(k_scale_percents, {}, [percent](std::uint16_t offered) {
            return std::abs(int{offered} - int{percent});
        });
    const auto index = static_cast<std::int32_t>(nearest - k_scale_percents.begin());
    return std::clamp(index - *recommended, steps.minimum, steps.maximum);
}

Result<std::uint16_t> read_scale(std::wstring_view device) {
    const auto source = find_source(device);
    if (!source) {
        return std::unexpected{source.error()};
    }
    const auto steps = read_steps(*source);
    if (!steps) {
        return std::unexpected{steps.error()};
    }
    if (const auto percent = current_percent(*steps)) {
        return *percent;
    }
    return make_unexpected(ErrorKind::Unsupported, "Windows reported an unknown zoom level.");
}

Status write_scale(std::wstring_view device, std::uint16_t percent) {
    const auto source = find_source(device);
    if (!source) {
        return std::unexpected{source.error()};
    }
    const auto steps = read_steps(*source);
    if (!steps) {
        return std::unexpected{steps.error()};
    }
    const auto relative = relative_step(*steps, percent);
    if (!relative) {
        return make_unexpected(ErrorKind::Unsupported, "Windows reported an unknown zoom level.");
    }
    SetScalePacket packet{
        header_for(k_set_scale_request, sizeof(SetScalePacket), *source), *relative
    };
    if (const LONG result = DisplayConfigSetDeviceInfo(&packet.header); result != ERROR_SUCCESS) {
        return std::unexpected{win32_error("Changing the zoom", static_cast<DWORD>(result))};
    }
    return {};
}

} // namespace viewport::host

// The zoom level ("Scale" in Windows Settings) of one display.
//
// Windows has no documented way to read or change it, so this uses the two DisplayConfig device
// info requests that the Settings app itself uses. If a Windows update removes them, these
// functions return an error and everything else keeps working.

#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>

#include "common/error.hpp"

namespace viewport::host {

/// The zoom levels Windows offers, in percent.
inline constexpr std::array<std::uint16_t, 12> k_scale_percents{
    100,
    125,
    150,
    175,
    200,
    225,
    250,
    300,
    350,
    400,
    450,
    500,
};

/// A display's zoom as Windows reports it: steps relative to the level Windows recommends.
struct ScaleSteps {
    std::int32_t minimum = 0; ///< Zero or negative: how far below the recommended level 100 % is.
    std::int32_t current = 0;
    std::int32_t maximum = 0;
};

/// The current zoom in percent; std::nullopt if the steps make no sense.
[[nodiscard]] std::optional<std::uint16_t> current_percent(const ScaleSteps& steps) noexcept;

/// The step that gets closest to `percent` without leaving what the display offers.
[[nodiscard]] std::optional<std::int32_t>
relative_step(const ScaleSteps& steps, std::uint16_t percent) noexcept;

/// The zoom of the display named `device` (as in "\\.\DISPLAY1"), in percent.
[[nodiscard]] Result<std::uint16_t> read_scale(std::wstring_view device);

/// Changes that display's zoom to `percent`, or the nearest level it offers.
[[nodiscard]] Status write_scale(std::wstring_view device, std::uint16_t percent);

} // namespace viewport::host

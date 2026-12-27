// What the client's encoder effort (1 = fastest, 7 = best picture, 4 = default) means on each
// maker's encoder. NVIDIA has seven presets (P1..P7), so it takes the number as it is.

#pragma once

#include <cstdint>

#include "protocol/constants.hpp"

namespace viewport::host {

/// AMD has three quality presets, so several efforts share one.
enum class AmfPreset : std::uint8_t {
    Speed,    ///< Efforts 1 to 3.
    Balanced, ///< 4 and 5.
    Quality,  ///< 6 and 7.
};

[[nodiscard]] constexpr AmfPreset amf_preset(std::uint8_t effort) noexcept {
    constexpr std::uint8_t k_first_balanced = 4;
    constexpr std::uint8_t k_first_quality = 6;
    if (effort < k_first_balanced) {
        return AmfPreset::Speed;
    }
    return effort < k_first_quality ? AmfPreset::Balanced : AmfPreset::Quality;
}

/// Intel's TargetUsage runs the other way: 1 = best quality, 7 = best speed.
[[nodiscard]] constexpr std::uint16_t qsv_target_usage(std::uint8_t effort) noexcept {
    return static_cast<std::uint16_t>(
        protocol::k_min_encoder_effort + protocol::k_max_encoder_effort - effort
    );
}

} // namespace viewport::host

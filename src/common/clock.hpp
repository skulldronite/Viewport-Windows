// Monotonic timestamps for latency measurement and protocol timestamps.

#pragma once

#include <chrono>
#include <cstdint>

namespace viewport {

/// Microseconds on this process's monotonic clock (QueryPerformanceCounter on Windows). Only
/// differences are meaningful; values from different machines need a measured clock offset.
[[nodiscard]] inline std::uint64_t monotonic_microseconds() noexcept {
    const auto now = std::chrono::steady_clock::now().time_since_epoch();
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(now).count()
    );
}

} // namespace viewport

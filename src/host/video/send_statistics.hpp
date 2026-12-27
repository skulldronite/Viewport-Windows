// The host's side of the periodic stream statistics: frames sent, frame rate, gaps between
// frames, encode time and data rate, summarised every k_stats_interval for host.log.
//
// Used only on the streamer thread (not thread-safe). Gaps longer than k_idle_gap are pauses in
// which the desktop did not change, not slow frames, so they are left out of the gap summary.

#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

#include "common/sample_summary.hpp"

namespace viewport::host {

class SendStatistics {
public:
    static constexpr std::chrono::milliseconds k_idle_gap{250};

    /// The first period starts at `now_us` (host monotonic clock).
    explicit SendStatistics(std::uint64_t now_us) noexcept : m_period_start_us{now_us} {}

    void on_frame_sent(
        std::uint64_t sent_us, std::uint64_t encode_us, std::size_t bytes, bool keyframe
    ) noexcept;

    /// A desktop image was captured. `presented`: how many times the desktop was drawn since the
    /// previous capture (more than one: capture missed some). `replaced`: the previous image had
    /// not been encoded yet, so it never will be.
    void on_image_captured(std::uint32_t presented, bool replaced) noexcept;

    /// Once a period of k_stats_interval has passed: its summary line, and a new period starts.
    [[nodiscard]] std::optional<std::string> report_if_due(std::uint64_t now_us);

private:
    std::uint64_t m_period_start_us;
    std::optional<std::uint64_t> m_last_sent_us; ///< Kept across periods.
    std::uint64_t m_frames = 0;
    std::uint64_t m_keyframes = 0;
    std::uint64_t m_bytes = 0;
    std::uint64_t m_largest_frame = 0;
    std::uint64_t m_presented = 0;
    std::uint64_t m_captured = 0;
    std::uint64_t m_replaced = 0;
    SampleSummary m_gap_us;
    SampleSummary m_encode_us;
};

} // namespace viewport::host

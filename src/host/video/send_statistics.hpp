// The host's side of the periodic stream statistics: frames sent, frame rate, gaps between
// frames, encode time and data rate, summarised every k_stats_interval for host.log. For
// debugging latency also: how old desktop images are when captured, how long they wait for
// their frame slot, how long sending takes, images replaced before encoding, input events
// injected and how long after an input the desktop next changed.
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

    /// A new desktop image was captured `age_us` after it reached the screen; `replaced`: an
    /// earlier image was still waiting to be encoded and is now dropped.
    void on_image_captured(std::uint64_t age_us, bool replaced) noexcept;

    /// The latest frame waited `slot_wait_us` from capture to encoding and took `send_us` to
    /// packetise, encrypt and send.
    void on_frame_timing(std::uint64_t slot_wait_us, std::uint64_t send_us) noexcept;

    /// The desktop changed `response_us` after an input was injected.
    void on_input_response(std::uint64_t response_us) noexcept;

    /// `count` input events were injected since the last call.
    void on_input_events(std::uint64_t count) noexcept { m_input_events += count; }

    /// Once a period of k_stats_interval has passed: its summary line, and a new period starts.
    [[nodiscard]] std::optional<std::string> report_if_due(std::uint64_t now_us);

private:
    std::uint64_t m_period_start_us;
    std::optional<std::uint64_t> m_last_sent_us; ///< Kept across periods.
    std::uint64_t m_frames = 0;
    std::uint64_t m_keyframes = 0;
    std::uint64_t m_bytes = 0;
    std::uint64_t m_largest_frame = 0;
    SampleSummary m_gap_us;
    SampleSummary m_encode_us;
    SampleSummary m_capture_age_us;
    std::uint64_t m_images_replaced = 0;
    SampleSummary m_slot_wait_us;
    SampleSummary m_send_us;
    std::uint64_t m_input_events = 0;
    SampleSummary m_input_response_us;
};

} // namespace viewport::host

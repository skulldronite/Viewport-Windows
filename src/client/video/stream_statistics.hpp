// Collects what happens to the stream on the client, for the periodic ClientStats report.
//
// The receiver thread records packets and complete frames, the video thread records decoding and
// presentation, and the reporter thread takes a report every k_stats_interval (which also starts
// the next period). All methods are thread-safe and cheap: a short lock, no allocation.
//
// Lag: host and client clocks are unrelated, so "now minus capture time" is only meaningful
// relative to its smallest value. The baseline is the smallest value seen over roughly the last
// minute (k_baseline_periods reports), so the slow drift between two PCs' clocks cannot build up
// into a fake lag over a long session, while a backlog lasting seconds still shows clearly.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <optional>

#include "common/sample_summary.hpp"
#include "protocol/control_messages.hpp"
#include "protocol/video_framing.hpp"

namespace viewport::client {

class StreamStatistics {
public:
    /// Reports whose smallest lag still counts toward the baseline (with the current period).
    static constexpr std::size_t k_baseline_periods = 12;

    /// The first period starts at `now_us` (client monotonic clock).
    explicit StreamStatistics(std::uint64_t now_us) noexcept : m_period_start_us{now_us} {}

    // Receiver thread.
    void on_video_packet(std::uint64_t newly_lost, std::uint64_t newly_ignored) noexcept;
    void on_frame_complete(const protocol::AssembledFrame& frame, std::uint64_t now_us) noexcept;

    // Video thread.
    void on_frames_discarded(std::uint64_t count) noexcept;
    void on_keyframe_request() noexcept;
    void on_frame_decoded(std::uint64_t decode_us) noexcept;
    void on_frame_superseded() noexcept;
    void on_frame_presented(
        std::uint64_t capture_time_us, std::uint64_t now_us, std::uint64_t present_wait_us
    ) noexcept;

    /// The period that ends at `now_us`; round_trip_us is left 0 for the caller to fill.
    [[nodiscard]] protocol::ClientStats take(std::uint64_t now_us) noexcept;

private:
    struct Period {
        std::uint64_t packets_received = 0;
        std::uint64_t packets_lost = 0;
        std::uint64_t packets_ignored = 0;
        std::uint64_t frames_received = 0;
        std::uint64_t frames_lost = 0;
        std::uint64_t frames_discarded = 0;
        std::uint64_t frames_superseded = 0;
        std::uint64_t keyframe_requests = 0;
        SampleSummary decode_us;
        SampleSummary present_wait_us;
        SampleSummary arrival_lag_us;
        SampleSummary display_lag_us;
        std::optional<std::int64_t> smallest_offset; ///< Of "now - capture time", this period.
    };

    /// Records `offset` ("now - capture time" in microseconds) and returns the lag it represents.
    [[nodiscard]] std::uint64_t lag_for(std::int64_t offset) noexcept;

    std::mutex m_mutex; ///< Guards everything below.
    std::uint64_t m_period_start_us;
    Period m_period;
    /// Smallest offsets of recent periods (ring buffer; empty slots never saw a frame).
    std::array<std::optional<std::int64_t>, k_baseline_periods> m_recent_offsets{};
    std::size_t m_next_slot = 0;
};

} // namespace viewport::client

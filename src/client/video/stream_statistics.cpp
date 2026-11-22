#include "client/video/stream_statistics.hpp"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <mutex>
#include <optional>

#include "protocol/control_messages.hpp"
#include "protocol/video_framing.hpp"

namespace viewport::client {

namespace {

[[nodiscard]] constexpr std::uint32_t saturate(std::uint64_t value) noexcept {
    return static_cast<std::uint32_t>(
        std::min<std::uint64_t>(value, std::numeric_limits<std::uint32_t>::max())
    );
}

/// "now - capture time", across two unrelated clocks: may be negative.
[[nodiscard]] constexpr std::int64_t
offset_of(std::uint64_t now_us, std::uint64_t capture_time_us) noexcept {
    return static_cast<std::int64_t>(now_us - capture_time_us);
}

} // namespace

void StreamStatistics::on_video_packet(
    std::uint64_t newly_lost, std::uint64_t newly_ignored
) noexcept {
    const std::scoped_lock lock{m_mutex};
    ++m_period.packets_received;
    m_period.packets_lost += newly_lost;
    m_period.packets_ignored += newly_ignored;
}

void StreamStatistics::on_frame_complete(
    const protocol::AssembledFrame& frame, std::uint64_t now_us
) noexcept {
    const std::int64_t offset = offset_of(now_us, frame.info.capture_time_us);
    const std::scoped_lock lock{m_mutex};
    ++m_period.frames_received;
    m_period.frames_lost += frame.frames_skipped;
    m_period.smallest_offset = std::min(m_period.smallest_offset.value_or(offset), offset);
    m_period.arrival_lag_us.add(lag_for(offset));
}

void StreamStatistics::on_frames_discarded(std::uint64_t count) noexcept {
    const std::scoped_lock lock{m_mutex};
    m_period.frames_discarded += count;
}

void StreamStatistics::on_keyframe_request() noexcept {
    const std::scoped_lock lock{m_mutex};
    ++m_period.keyframe_requests;
}

void StreamStatistics::on_frame_decoded(std::uint64_t decode_us) noexcept {
    const std::scoped_lock lock{m_mutex};
    m_period.decode_us.add(decode_us);
}

void StreamStatistics::on_frame_superseded() noexcept {
    const std::scoped_lock lock{m_mutex};
    ++m_period.frames_superseded;
}

void StreamStatistics::on_frame_presented(
    std::uint64_t capture_time_us, std::uint64_t now_us, std::uint64_t present_wait_us
) noexcept {
    const std::int64_t offset = offset_of(now_us, capture_time_us);
    const std::scoped_lock lock{m_mutex};
    m_period.present_wait_us.add(present_wait_us);
    m_period.display_lag_us.add(lag_for(offset));
}

std::uint64_t StreamStatistics::lag_for(std::int64_t offset) noexcept {
    // The baseline comes from arrivals only; a picture is always shown after it arrived.
    std::optional<std::int64_t> baseline = m_period.smallest_offset;
    for (const auto& recent : m_recent_offsets) {
        if (recent) {
            baseline = std::min(baseline.value_or(*recent), *recent);
        }
    }
    if (!baseline || offset <= *baseline) {
        return 0;
    }
    return static_cast<std::uint64_t>(offset - *baseline);
}

protocol::ClientStats StreamStatistics::take(std::uint64_t now_us) noexcept {
    const std::scoped_lock lock{m_mutex};
    const Period& period = m_period;
    constexpr std::uint64_t k_us_per_ms = 1000;
    const protocol::ClientStats stats{
        .period_ms = saturate((now_us - m_period_start_us) / k_us_per_ms),
        .packets_received = saturate(period.packets_received),
        .packets_lost = saturate(period.packets_lost),
        .packets_ignored = saturate(period.packets_ignored),
        .frames_received = saturate(period.frames_received),
        .frames_lost = saturate(period.frames_lost),
        .frames_discarded = saturate(period.frames_discarded),
        .frames_decoded = saturate(period.decode_us.count()),
        .frames_superseded = saturate(period.frames_superseded),
        .frames_presented = saturate(period.present_wait_us.count()),
        .keyframe_requests = saturate(period.keyframe_requests),
        .decode_avg_us = saturate(period.decode_us.average()),
        .decode_max_us = saturate(period.decode_us.max()),
        .present_wait_avg_us = saturate(period.present_wait_us.average()),
        .present_wait_max_us = saturate(period.present_wait_us.max()),
        .arrival_lag_avg_us = saturate(period.arrival_lag_us.average()),
        .arrival_lag_max_us = saturate(period.arrival_lag_us.max()),
        .display_lag_avg_us = saturate(period.display_lag_us.average()),
        .display_lag_max_us = saturate(period.display_lag_us.max()),
        .round_trip_us = 0,
    };

    m_recent_offsets.at(m_next_slot) = m_period.smallest_offset;
    m_next_slot = (m_next_slot + 1) % m_recent_offsets.size();
    m_period = {};
    m_period_start_us = now_us;
    return stats;
}

} // namespace viewport::client

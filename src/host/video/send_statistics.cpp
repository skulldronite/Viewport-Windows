#include "host/video/send_statistics.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <string>

#include "protocol/stream_stats.hpp"

namespace viewport::host {

namespace {

constexpr std::uint64_t k_us_per_second = 1'000'000;
constexpr std::uint64_t k_us_per_ms = 1000;
constexpr std::uint64_t k_bytes_per_kilobyte = 1024;
constexpr std::uint64_t k_bits_per_byte = 8;

/// `numerator / denominator` with one decimal ("59.9").
[[nodiscard]] std::string one_decimal(std::uint64_t numerator, std::uint64_t denominator) {
    constexpr std::uint64_t k_tenths = 10;
    const std::uint64_t tenths = denominator == 0 ? 0 : numerator * k_tenths / denominator;
    return std::format("{}.{}", tenths / k_tenths, tenths % k_tenths);
}

} // namespace

void SendStatistics::on_frame_sent(
    std::uint64_t sent_us, std::uint64_t encode_us, std::size_t bytes, bool keyframe
) noexcept {
    ++m_frames;
    if (keyframe) {
        ++m_keyframes;
    }
    m_bytes += bytes;
    m_largest_frame = std::max<std::uint64_t>(m_largest_frame, bytes);
    m_encode_us.add(encode_us);
    constexpr auto k_idle_us =
        static_cast<std::uint64_t>(std::chrono::microseconds{k_idle_gap}.count());
    if (m_last_sent_us && sent_us >= *m_last_sent_us && sent_us - *m_last_sent_us <= k_idle_us) {
        m_gap_us.add(sent_us - *m_last_sent_us);
    }
    m_last_sent_us = sent_us;
}

void SendStatistics::on_image_captured(std::uint64_t age_us, bool replaced) noexcept {
    m_capture_age_us.add(age_us);
    if (replaced) {
        ++m_images_replaced;
    }
}

void SendStatistics::on_frame_timing(std::uint64_t slot_wait_us, std::uint64_t send_us) noexcept {
    m_slot_wait_us.add(slot_wait_us);
    m_send_us.add(send_us);
}

void SendStatistics::on_input_response(std::uint64_t response_us) noexcept {
    m_input_response_us.add(response_us);
}

std::optional<std::string> SendStatistics::report_if_due(std::uint64_t now_us) {
    constexpr auto k_interval_us =
        static_cast<std::uint64_t>(std::chrono::microseconds{protocol::k_stats_interval}.count());
    const std::uint64_t period_us = now_us - m_period_start_us;
    if (now_us < m_period_start_us || period_us < k_interval_us) {
        return std::nullopt;
    }

    using protocol::format_milliseconds;
    std::string line = std::format(
        "{} ms: {} frames ({} fps, {} keyframes), gap {}/{}/{} ms (min/avg/max), encode {}/{} ms "
        "(avg/max), {} Mbps, largest frame {} KB",
        period_us / k_us_per_ms,
        m_frames,
        one_decimal(m_frames * k_us_per_second, period_us),
        m_keyframes,
        format_milliseconds(m_gap_us.min()),
        format_milliseconds(m_gap_us.average()),
        format_milliseconds(m_gap_us.max()),
        format_milliseconds(m_encode_us.average()),
        format_milliseconds(m_encode_us.max()),
        one_decimal(m_bytes * k_bits_per_byte, period_us), // bits per microsecond = Mbit/s
        (m_largest_frame + k_bytes_per_kilobyte - 1) / k_bytes_per_kilobyte
    );
    line += std::format(
        "; capture age {}/{} ms, slot wait {}/{} ms, send {}/{} ms, {} images replaced; input {} "
        "events, input to screen change {}/{} ms ({} measured) (avg/max)",
        format_milliseconds(m_capture_age_us.average()),
        format_milliseconds(m_capture_age_us.max()),
        format_milliseconds(m_slot_wait_us.average()),
        format_milliseconds(m_slot_wait_us.max()),
        format_milliseconds(m_send_us.average()),
        format_milliseconds(m_send_us.max()),
        m_images_replaced,
        m_input_events,
        format_milliseconds(m_input_response_us.average()),
        format_milliseconds(m_input_response_us.max()),
        m_input_response_us.count()
    );

    m_period_start_us = now_us;
    m_frames = 0;
    m_keyframes = 0;
    m_bytes = 0;
    m_largest_frame = 0;
    m_gap_us = {};
    m_encode_us = {};
    m_capture_age_us = {};
    m_images_replaced = 0;
    m_slot_wait_us = {};
    m_send_us = {};
    m_input_events = 0;
    m_input_response_us = {};
    return line;
}

} // namespace viewport::host

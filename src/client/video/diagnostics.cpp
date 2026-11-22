#include "client/video/diagnostics.hpp"

#include <algorithm>
#include <cstdint>
#include <format>
#include <mutex>
#include <optional>
#include <string>
#include <utility>

#include "common/log.hpp"
#include "protocol/stream_stats.hpp"

namespace viewport::client {

void Diagnostics::on_input_sent(std::uint64_t events) noexcept {
    const std::scoped_lock lock{m_mutex};
    m_input_events += events;
}

void Diagnostics::on_input_resent() noexcept {
    const std::scoped_lock lock{m_mutex};
    ++m_input_resends;
}

void Diagnostics::on_input_acknowledged(std::uint64_t waited_us) noexcept {
    const std::scoped_lock lock{m_mutex};
    m_input_ack_us.add(waited_us);
}

void Diagnostics::on_frame_assembled(std::uint64_t assembly_us) noexcept {
    const std::scoped_lock lock{m_mutex};
    m_assembly_us.add(assembly_us);
}

void Diagnostics::on_visible_input(
    std::uint64_t now_us, std::optional<std::uint64_t> queued_us
) noexcept {
    const std::scoped_lock lock{m_mutex};
    if (queued_us) {
        m_queue_us.add(*queued_us);
    } else {
        ++m_queue_unknown;
    }
    if (!m_input_waiting_since) {
        m_input_waiting_since = now_us - std::min(queued_us.value_or(0), now_us);
    }
}

void Diagnostics::on_decoder_output(std::uint32_t frames_behind) noexcept {
    const std::scoped_lock lock{m_mutex};
    ++m_decoded;
    if (frames_behind != 0) {
        ++m_decoded_late;
        m_most_behind = std::max(m_most_behind, frames_behind);
    }
}

void Diagnostics::on_present(std::uint64_t now_us) noexcept {
    const std::scoped_lock lock{m_mutex};
    if (m_input_waiting_since && now_us >= *m_input_waiting_since) {
        const std::uint64_t waited_us = now_us - *m_input_waiting_since;
        m_input_to_present_us.add(waited_us);
        m_input_waiting_since.reset();
        if (waited_us >= k_slow_input_us) {
            ++m_slow_inputs;
            constexpr std::uint64_t k_us_per_ms = 1000;
            log::info(
                "slow input: {} ms from a press to the next frame shown", waited_us / k_us_per_ms
            );
        }
    }
    if (m_last_present_us && now_us >= *m_last_present_us
        && now_us - *m_last_present_us <= k_idle_gap_us) {
        m_present_gap_us.add(now_us - *m_last_present_us);
    }
    m_last_present_us = now_us;
}

void Diagnostics::on_present_repeated() noexcept {
    const std::scoped_lock lock{m_mutex};
    ++m_repeats;
}

void Diagnostics::on_displayed(std::uint64_t present_to_screen_us) noexcept {
    const std::scoped_lock lock{m_mutex};
    m_display_us.add(present_to_screen_us);
}

void Diagnostics::on_display_timing_unavailable() noexcept {
    const std::scoped_lock lock{m_mutex};
    ++m_display_unavailable;
}

std::string Diagnostics::take_line() {
    const std::scoped_lock lock{m_mutex};
    using protocol::format_milliseconds;
    std::string line = std::format(
        "press to next frame presented {}/{} ms ({} measured, {} over 150 ms), window queue "
        "{}/{} ms ({} unknown); ",
        format_milliseconds(m_input_to_present_us.average()),
        format_milliseconds(m_input_to_present_us.max()),
        m_input_to_present_us.count(),
        m_slow_inputs,
        format_milliseconds(m_queue_us.average()),
        format_milliseconds(m_queue_us.max()),
        m_queue_unknown
    );
    line += std::format(
        "decoder output {} pictures, {} of an earlier frame (up to {} behind); {} repeated "
        "presents; ",
        m_decoded,
        m_decoded_late,
        m_most_behind,
        m_repeats
    );
    line += std::format(
        "input {} events, {} resends, ack {}/{} ms; frame arrival spread {}/{} ms; present gap "
        "{}/{}/{} ms; present to screen {}/{} ms ({} measured, {} unavailable) "
        "(min/avg/max, avg/max)",
        m_input_events,
        m_input_resends,
        format_milliseconds(m_input_ack_us.average()),
        format_milliseconds(m_input_ack_us.max()),
        format_milliseconds(m_assembly_us.average()),
        format_milliseconds(m_assembly_us.max()),
        format_milliseconds(m_present_gap_us.min()),
        format_milliseconds(m_present_gap_us.average()),
        format_milliseconds(m_present_gap_us.max()),
        format_milliseconds(m_display_us.average()),
        format_milliseconds(m_display_us.max()),
        m_display_us.count(),
        m_display_unavailable
    );
    m_input_events = 0;
    m_input_resends = 0;
    m_input_ack_us = {};
    m_assembly_us = {};
    m_queue_us = {};
    m_queue_unknown = 0;
    m_input_to_present_us = {};
    m_slow_inputs = 0;
    m_present_gap_us = {};
    m_display_us = {};
    m_display_unavailable = 0;
    m_decoded = 0;
    m_decoded_late = 0;
    m_most_behind = 0;
    m_repeats = 0;
    return line;
}

} // namespace viewport::client

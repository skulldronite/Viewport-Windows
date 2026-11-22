// Extra client measurements for debugging latency, reported as a text line every
// k_stats_interval (to client.log and, as a ClientLog message, to host.log):
//
// - input: time from sending an event until the host acknowledged it (the round trip of the
//   input path: a stall in the laptop's Wi-Fi upload shows here, not in the video numbers),
//   events sent and resends;
// - network: time from a frame's first packet to its last (how long Wi-Fi took to deliver it);
// - display: gaps between presented frames (judder), and the time from Present until the frame
//   was actually on screen according to DXGI's frame statistics (the compositor's and the
//   display's share of the latency).
//
// Thread-safe; every method takes a short lock.

#pragma once

#include <cstdint>
#include <mutex>
#include <optional>
#include <string>

#include "common/sample_summary.hpp"

namespace viewport::client {

class Diagnostics {
public:
    // Receiver thread (input acknowledgements also arrive there) and UI thread (input).
    void on_input_sent(std::uint64_t events) noexcept;
    void on_input_resent() noexcept;
    void on_input_acknowledged(std::uint64_t waited_us) noexcept;
    void on_frame_assembled(std::uint64_t assembly_us) noexcept;

    // Video thread.
    void on_present(std::uint64_t now_us) noexcept;
    void on_displayed(std::uint64_t present_to_screen_us) noexcept;
    void on_display_timing_unavailable() noexcept;

    /// The period's line (and a new period starts).
    [[nodiscard]] std::string take_line();

private:
    /// Gaps longer than this are pauses (nothing changed on the host), not judder.
    static constexpr std::uint64_t k_idle_gap_us = 250'000;

    std::mutex m_mutex;
    std::uint64_t m_input_events = 0;
    std::uint64_t m_input_resends = 0;
    SampleSummary m_input_ack_us;
    SampleSummary m_assembly_us;
    std::optional<std::uint64_t> m_last_present_us; ///< Kept across periods.
    SampleSummary m_present_gap_us;
    SampleSummary m_display_us;
    std::uint64_t m_display_unavailable = 0;
};

} // namespace viewport::client

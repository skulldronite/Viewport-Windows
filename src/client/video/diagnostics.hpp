// Extra client measurements for debugging latency, reported as a text line every
// k_stats_interval (to client.log and, as a ClientLog message, to host.log):
//
// - input: time from sending an event until the host acknowledged it (the round trip of the
//   input path: a stall in the laptop's Wi-Fi upload shows here, not in the video numbers),
//   events sent and resends;
// - network: time from a frame's first packet to its last (how long Wi-Fi took to deliver it);
// - display: gaps between presented frames (judder), and the time from Present until the frame
//   was actually on screen according to DXGI's frame statistics (the compositor's and the
//   display's share of the latency);
// - end to end: from the moment Windows registered a key, click or wheel on this laptop until
//   the next frame was presented (everything but the display itself), and how long such input
//   waited in the stream window's message queue before it was sent.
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

    // UI thread: a key or button press or wheel step, sent at `now_us`, which Windows registered
    // `queued_us` earlier (std::nullopt: unknown, e.g. from the keyboard hook).
    void on_visible_input(std::uint64_t now_us, std::optional<std::uint64_t> queued_us) noexcept;

    // Video thread.
    /// The decoder returned the picture of the frame `frames_behind` before the one just decoded
    /// (0 = the same frame, as it should be).
    void on_decoder_output(std::uint32_t frames_behind) noexcept;
    void on_present(std::uint64_t now_us) noexcept;
    void on_present_repeated() noexcept;
    void on_displayed(std::uint64_t present_to_screen_us) noexcept;
    void on_display_timing_unavailable() noexcept;

    /// The period's line (and a new period starts).
    [[nodiscard]] std::string take_line();

private:
    /// Gaps longer than this are pauses (nothing changed on the host), not judder.
    static constexpr std::uint64_t k_idle_gap_us = 250'000;
    /// Presses at least this slow to reach the screen are counted and logged one by one.
    static constexpr std::uint64_t k_slow_input_us = 150'000;

    std::mutex m_mutex;
    std::uint64_t m_input_events = 0;
    std::uint64_t m_input_resends = 0;
    SampleSummary m_input_ack_us;
    SampleSummary m_assembly_us;
    SampleSummary m_queue_us;
    std::uint64_t m_queue_unknown = 0;
    std::optional<std::uint64_t> m_input_waiting_since; ///< Oldest press not yet answered.
    SampleSummary m_input_to_present_us;
    std::uint64_t m_slow_inputs = 0;                ///< Presses that took k_slow_input_us or more.
    std::optional<std::uint64_t> m_last_present_us; ///< Kept across periods.
    SampleSummary m_present_gap_us;
    SampleSummary m_display_us;
    std::uint64_t m_display_unavailable = 0;
    std::uint64_t m_decoded = 0;
    std::uint64_t m_decoded_late = 0; ///< Pictures of an earlier frame than the one decoded.
    std::uint32_t m_most_behind = 0;
    std::uint64_t m_repeats = 0;
};

} // namespace viewport::client

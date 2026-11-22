// Decides when the streamer may encode the next frame: at most one frame per interval, on a
// fixed grid of slots.
//
// The grid is what keeps the rate at the target. The host monitor refreshes faster than the
// stream (144 Hz against 60 fps), so a new desktop image usually arrives a little after a slot;
// measuring the next interval from that late start (or from the end of encoding) would lose
// time on every frame (DEFERRED-1: ~48 fps or worse). Instead each slot is one interval after the
// previous slot, however late the frame in it started, and frames arriving up to k_tolerance
// early still count, so desktop images that arrive exactly at the stream's rate are not halved
// by jitter. After a pause (no frame for more than an interval) the grid restarts at the next
// frame, so it never "catches up" with a burst.

#pragma once

#include <chrono>
#include <optional>

namespace viewport::host {

class FramePacer {
public:
    using Clock = std::chrono::steady_clock;

    /// `interval` must be positive (one second / frame rate).
    explicit FramePacer(Clock::duration interval) noexcept
        : m_interval{interval}, m_tolerance{interval / k_tolerance_divisor} {}

    /// May a frame start at `now`?
    [[nodiscard]] bool ready(Clock::time_point now) const noexcept {
        return !m_next_slot || now + m_tolerance >= *m_next_slot;
    }

    /// How long until a frame may start (zero if ready()).
    [[nodiscard]] Clock::duration wait(Clock::time_point now) const noexcept;

    /// A frame started at `started` (which ready() allowed): moves to the next slot.
    void on_frame(Clock::time_point started) noexcept;

private:
    /// Early arrivals within interval / k_tolerance_divisor (about 2 ms at 60 fps) count.
    static constexpr int k_tolerance_divisor = 8;

    Clock::duration m_interval;
    Clock::duration m_tolerance;
    std::optional<Clock::time_point> m_next_slot;
};

} // namespace viewport::host

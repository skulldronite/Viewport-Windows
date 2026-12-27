// Decides when the streamer may encode the next frame: one frame per interval on average, and
// never more than one frame ahead of that.
//
// Each frame books one slot, and a frame may start up to a whole interval before its slot. The
// host monitor refreshes faster than the stream (144 Hz against 60 fps), so desktop images come
// unevenly: two of them 7 ms apart, then a longer gap. Holding every frame to its own slot threw
// the second of such a pair away (about 6 frames a second from a desktop drawing 54); letting it
// run one slot early sends both, while the average still cannot exceed the stream's rate. After
// a pause the slots restart at the next frame, so missed ones are never made up.

#pragma once

#include <chrono>
#include <optional>

namespace viewport::host {

class FramePacer {
public:
    using Clock = std::chrono::steady_clock;

    /// `interval` must be positive (one second / frame rate).
    explicit FramePacer(Clock::duration interval) noexcept : m_interval{interval} {}

    /// May a frame start at `now`?
    [[nodiscard]] bool ready(Clock::time_point now) const noexcept {
        return !m_next_slot || now + m_interval >= *m_next_slot;
    }

    /// How long until a frame may start (zero if ready()).
    [[nodiscard]] Clock::duration wait(Clock::time_point now) const noexcept;

    /// A frame started at `started` (which ready() allowed): moves to the next slot.
    void on_frame(Clock::time_point started) noexcept;

private:
    Clock::duration m_interval;
    std::optional<Clock::time_point> m_next_slot;
};

} // namespace viewport::host

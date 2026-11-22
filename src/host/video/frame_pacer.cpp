#include "host/video/frame_pacer.hpp"

#include <algorithm>

namespace viewport::host {

FramePacer::Clock::duration FramePacer::wait(Clock::time_point now) const noexcept {
    if (!m_next_slot || ready(now)) {
        return Clock::duration::zero();
    }
    return std::max(*m_next_slot - m_tolerance - now, Clock::duration::zero());
}

void FramePacer::on_frame(Clock::time_point started) noexcept {
    // The slot this frame used; a frame a whole interval past its slot means the desktop was
    // idle, so the grid restarts here instead of allowing a burst of "missed" slots.
    Clock::time_point slot = m_next_slot.value_or(started);
    if (started - slot >= m_interval) {
        slot = started;
    }
    m_next_slot = slot + m_interval;
}

} // namespace viewport::host

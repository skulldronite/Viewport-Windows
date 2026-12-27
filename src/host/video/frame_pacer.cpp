#include "host/video/frame_pacer.hpp"

#include <algorithm>

namespace viewport::host {

FramePacer::Clock::duration FramePacer::wait(Clock::time_point now) const noexcept {
    if (!m_next_slot || ready(now)) {
        return Clock::duration::zero();
    }
    return std::max(*m_next_slot - m_interval - now, Clock::duration::zero());
}

void FramePacer::on_frame(Clock::time_point started) noexcept {
    // A frame later than its slot (the desktop was idle) moves the grid to itself, so missed
    // slots are never made up in a burst.
    m_next_slot = std::max(m_next_slot.value_or(started), started) + m_interval;
}

} // namespace viewport::host

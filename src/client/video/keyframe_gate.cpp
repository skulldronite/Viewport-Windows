#include "client/video/keyframe_gate.hpp"

#include <chrono>
#include <cstdint>

namespace viewport::client {

KeyframeGate::Decision KeyframeGate::on_frame(
    bool keyframe, std::uint32_t frames_skipped, std::chrono::steady_clock::time_point now
) {
    if (keyframe) {
        m_waiting = false;
        m_last_request.reset();
        return Decision{.decode = true, .request_keyframe = false};
    }
    if (frames_skipped > 0) {
        m_waiting = true; // a reference frame is missing: everything after it is corrupt
    }
    if (!m_waiting) {
        return Decision{.decode = true, .request_keyframe = false};
    }
    const bool due = !m_last_request || now - *m_last_request >= k_request_interval;
    if (due) {
        m_last_request = now;
    }
    return Decision{.decode = false, .request_keyframe = due};
}

} // namespace viewport::client

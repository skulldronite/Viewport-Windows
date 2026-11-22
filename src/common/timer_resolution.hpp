// RAII scope that raises the Windows timer resolution to 1 ms.
//
// By default Windows wakes timed waits on a ~15.6 ms tick, so a wait meant to last a few
// milliseconds can overrun by up to a whole tick; for 60 fps pacing that is a lost frame. Since
// Windows 10 2004 the setting applies to the calling process only. Hold the scope only while
// latency matters (e.g. while streaming): a finer tick costs a little power.

#pragma once

#include <windows.h>

#include <timeapi.h>

namespace viewport {

class TimerResolutionScope {
public:
    TimerResolutionScope() noexcept : m_active{timeBeginPeriod(k_period_ms) == TIMERR_NOERROR} {}

    TimerResolutionScope(const TimerResolutionScope&) = delete;
    TimerResolutionScope& operator=(const TimerResolutionScope&) = delete;
    TimerResolutionScope(TimerResolutionScope&&) = delete;
    TimerResolutionScope& operator=(TimerResolutionScope&&) = delete;

    ~TimerResolutionScope() {
        if (m_active) {
            timeEndPeriod(k_period_ms);
        }
    }

    /// False if Windows refused (timed waits then keep the default resolution).
    [[nodiscard]] bool active() const noexcept { return m_active; }

private:
    static constexpr UINT k_period_ms = 1;
    bool m_active;
};

} // namespace viewport

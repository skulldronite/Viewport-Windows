// What the input injector has done lately, shared with the streamer for diagnostics: the
// streamer measures how long after an input the desktop next changed (the host application's
// and the compositor's share of the latency).

#pragma once

#include <atomic>
#include <cstdint>

namespace viewport::host {

struct InputActivity {
    /// Host monotonic time (microseconds) of the latest key or button press or wheel step
    /// injected; 0 = none yet. Releases and mouse moves do not count: they usually change nothing
    /// in the captured image (the pointer is not part of it).
    std::atomic<std::uint64_t> last_injected_us{0};
    /// Events injected so far.
    std::atomic<std::uint64_t> events{0};
};

} // namespace viewport::host

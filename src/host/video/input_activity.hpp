// What the input injector has done lately, shared with the streamer for diagnostics: the
// streamer measures how long after an input the desktop next changed (the host application's
// and the compositor's share of the latency).

#pragma once

#include <atomic>
#include <cstdint>

namespace viewport::host {

struct InputActivity {
    /// Host monotonic time (microseconds) of the latest key, button or wheel injection; 0 = none
    /// yet. Mouse moves do not count: the pointer is not part of the captured image, so they
    /// usually change nothing on it.
    std::atomic<std::uint64_t> last_injected_us{0};
    /// Events injected so far.
    std::atomic<std::uint64_t> events{0};
};

} // namespace viewport::host

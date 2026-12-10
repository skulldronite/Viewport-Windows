// Keeps this PC and its display from going to sleep while the object exists.
//
// Windows ties the request to the calling thread (and drops it when that thread ends), so create
// and destroy it on a thread that outlives it, such as the UI thread.

#pragma once

#include <windows.h>

namespace viewport {

class KeepAwake {
public:
    KeepAwake() noexcept {
        SetThreadExecutionState(
            static_cast<EXECUTION_STATE>(ES_CONTINUOUS)
            | static_cast<EXECUTION_STATE>(ES_SYSTEM_REQUIRED)
            | static_cast<EXECUTION_STATE>(ES_DISPLAY_REQUIRED)
        );
    }

    ~KeepAwake() { SetThreadExecutionState(static_cast<EXECUTION_STATE>(ES_CONTINUOUS)); }

    KeepAwake(const KeepAwake&) = delete;
    KeepAwake& operator=(const KeepAwake&) = delete;
    KeepAwake(KeepAwake&&) = delete;
    KeepAwake& operator=(KeepAwake&&) = delete;
};

} // namespace viewport

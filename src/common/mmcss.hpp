// Registers the current thread with the Multimedia Class Scheduler Service for the lifetime of
// the object, so Windows schedules it as time-critical media work. Link avrt.lib to use it.

#pragma once

#include <windows.h>

#include <avrt.h>

namespace viewport {

class MmcssScope {
public:
    /// `task` is an MMCSS task name such as L"Capture" or L"Playback". Failure is harmless: the
    /// thread simply keeps its normal priority.
    explicit MmcssScope(const wchar_t* task) noexcept
        : m_handle{AvSetMmThreadCharacteristicsW(task, &m_task_index)} {}

    MmcssScope(const MmcssScope&) = delete;
    MmcssScope& operator=(const MmcssScope&) = delete;
    MmcssScope(MmcssScope&&) = delete;
    MmcssScope& operator=(MmcssScope&&) = delete;

    ~MmcssScope() {
        if (m_handle != nullptr) {
            AvRevertMmThreadCharacteristics(m_handle);
        }
    }

private:
    DWORD m_task_index = 0;
    HANDLE m_handle = nullptr;
};

} // namespace viewport

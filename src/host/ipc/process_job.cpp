#include "host/ipc/process_job.hpp"

#include <windows.h>

#include <wil/resource.h>

#include "common/error.hpp"

namespace viewport::host::ipc {

Result<wil::unique_handle> kill_on_close_job() {
    wil::unique_handle job{CreateJobObjectW(nullptr, nullptr)};
    if (!job) {
        return std::unexpected{last_win32_error("CreateJobObject")};
    }
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (SetInformationJobObject(
            job.get(), JobObjectExtendedLimitInformation, &limits, sizeof(limits)
        )
        == FALSE) {
        return std::unexpected{last_win32_error("SetInformationJobObject")};
    }
    return job;
}

} // namespace viewport::host::ipc

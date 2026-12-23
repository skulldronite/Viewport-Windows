// A job object that ends the processes in it when whoever holds it goes away.

#pragma once

#include <wil/resource.h>

#include "common/error.hpp"

namespace viewport::host::ipc {

/// A job whose processes are ended when its last handle closes.
[[nodiscard]] Result<wil::unique_handle> kill_on_close_job();

} // namespace viewport::host::ipc

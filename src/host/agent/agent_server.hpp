// The agent's side of the pipe: does what the host window asks with a HostEngine and sends back
// what the engine produces.

#pragma once

#include "common/error.hpp"
#include "host/engine/host_engine.hpp"
#include "host/ipc/pipe.hpp"

namespace viewport::host::agent {

/// Serves commands until the connection ends; then stops everything and releases any keys held
/// down. Success if the other end simply closed. The window must already have been verified.
[[nodiscard]] Status serve(ipc::PipeConnection& connection, HostEngine& engine);

} // namespace viewport::host::agent

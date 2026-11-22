// Builds a real Windows cursor from the host's pointer shape, so the laptop's own cursor (which
// moves with no network delay) looks exactly like the host's.

#pragma once

#include <windows.h>

#include <wil/resource.h>

#include "common/error.hpp"
#include "protocol/control_messages.hpp"

namespace viewport::client {

/// `shape` must be valid (as decode_control_message guarantees).
[[nodiscard]] Result<wil::unique_hcursor> create_cursor(const protocol::CursorShape& shape);

} // namespace viewport::client

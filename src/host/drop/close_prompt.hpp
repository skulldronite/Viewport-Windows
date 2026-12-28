// What is asked before closing would stop a sending or leave items unsent.

#pragma once

#include <cstddef>
#include <optional>

#include "ui/confirm.hpp"

namespace viewport::host::drop {

/// For the "Send To PC" window's X: it keeps the list. std::nullopt: close without asking.
[[nodiscard]] std::optional<ui::Question> tile_close_prompt(bool sending, std::size_t unsent);

/// For closing Viewport Host: the list is lost.
[[nodiscard]] std::optional<ui::Question> host_close_prompt(bool sending, std::size_t unsent);

} // namespace viewport::host::drop

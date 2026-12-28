// The user at the screen, as the owner of the Explorer shell: files that are dragged and
// dropped are read and written as them, also when this program was elevated with another
// account.

#pragma once

#include <windows.h>

#include <wil/resource.h>

#include <filesystem>
#include <memory>

namespace viewport::host::drop {

/// A primary token of the shell's process; empty if there is no shell or it cannot be had.
[[nodiscard]] wil::unique_handle shell_user_token() noexcept;

/// Makes this thread act as that user until the result is released; null if it cannot.
[[nodiscard]] std::shared_ptr<void> act_as_shell_user();

/// That user's folder for temporary files of this program; empty if it cannot be found.
[[nodiscard]] std::filesystem::path shell_user_cache();

} // namespace viewport::host::drop

// The locked folder the temporary service runs from.
//
// The window's exe may sit anywhere, including places the user (or malware running as the user)
// can write to, so a LocalSystem service must not start from there. It is copied into a new
// folder under %ProgramData% that only SYSTEM and Administrators can touch. The folder's name is
// random and it is created with its permissions in one step, so nobody can prepare it first.

#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string_view>

#include "common/error.hpp"

namespace viewport::host::service {

enum class StagingAccess : std::uint8_t {
    Administrators, ///< SYSTEM and elevated Administrators.
    CurrentUser,    ///< Those and this user: tests run unelevated.
};

/// Staging folders are named this followed by 32 hex digits.
inline constexpr std::wstring_view k_staging_prefix = L"Viewport-";

/// %ProgramData%.
[[nodiscard]] Result<std::filesystem::path> program_data_directory();

/// Copies `source` into a new locked folder under `root`; returns the copy's path.
[[nodiscard]] Result<std::filesystem::path> stage_executable(
    const std::filesystem::path& source, const std::filesystem::path& root, StagingAccess access
);

/// Removes every staging folder under `root` whose owner `access` allows, with the files in it.
/// Folders still in use stay. Returns how many were removed.
std::size_t remove_stale_stages(const std::filesystem::path& root, StagingAccess access) noexcept;

} // namespace viewport::host::service

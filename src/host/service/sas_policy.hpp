// The Windows policy that lets a service send Ctrl+Alt+Del (SoftwareSASGeneration).
//
// It is allowed while the service runs and then put back as it was. What it was is kept in the
// registry, not in memory, so that a crash is undone by whoever cleans up next.

#pragma once

#include <windows.h>

#include <string>

#include "common/error.hpp"

namespace viewport::host::service {

/// Where the policy and the note of its previous value live; tests use keys of their own.
struct SasPolicyKeys {
    HKEY root = nullptr;
    std::wstring policy; ///< The key holding SoftwareSASGeneration.
    std::wstring backup; ///< Where the previous value is noted while it is changed.
};

/// The real ones, under HKEY_LOCAL_MACHINE (changing them needs Administrators).
[[nodiscard]] SasPolicyKeys system_sas_policy_keys();

/// Lets services send Ctrl+Alt+Del, noting the previous setting first.
[[nodiscard]] Status allow_software_sas(const SasPolicyKeys& keys);

/// Puts the setting back as it was. Succeeds if nothing had been changed.
[[nodiscard]] Status restore_software_sas(const SasPolicyKeys& keys);

} // namespace viewport::host::service

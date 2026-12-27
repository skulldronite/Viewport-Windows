#include "host/service/sas_policy.hpp"

#include <windows.h>

#include <wil/resource.h>

#include <cstdint>
#include <optional>
#include <string>

#include "common/error.hpp"

namespace viewport::host::service {

namespace {

constexpr const wchar_t* k_value = L"SoftwareSASGeneration";
constexpr const wchar_t* k_previous = L"PreviousSoftwareSASGeneration";
/// Noted when there was no value before.
constexpr DWORD k_absent = 0xFFFF'FFFF;
/// The policy's "services may" bit; the other bit is for accessibility programs.
constexpr DWORD k_services = 1;

/// The DWORD there, or std::nullopt if there is none.
[[nodiscard]] Result<std::optional<DWORD>>
read(HKEY root, const std::wstring& key, const wchar_t* name) {
    DWORD value = 0;
    DWORD size = sizeof(value);
    const LSTATUS status =
        RegGetValueW(root, key.c_str(), name, RRF_RT_REG_DWORD, nullptr, &value, &size);
    if (status == ERROR_FILE_NOT_FOUND) {
        return std::optional<DWORD>{};
    }
    if (status != ERROR_SUCCESS) {
        return std::unexpected{
            win32_error("reading the Ctrl+Alt+Del policy", static_cast<std::uint32_t>(status))
        };
    }
    return std::optional{value};
}

[[nodiscard]] Status write(HKEY root, const std::wstring& key, const wchar_t* name, DWORD value) {
    const LSTATUS status =
        RegSetKeyValueW(root, key.c_str(), name, REG_DWORD, &value, sizeof(value));
    if (status != ERROR_SUCCESS) {
        return std::unexpected{
            win32_error("setting the Ctrl+Alt+Del policy", static_cast<std::uint32_t>(status))
        };
    }
    return {};
}

[[nodiscard]] Status remove(HKEY root, const std::wstring& key, const wchar_t* name) {
    const LSTATUS status = RegDeleteKeyValueW(root, key.c_str(), name);
    if (status != ERROR_SUCCESS && status != ERROR_FILE_NOT_FOUND) {
        return std::unexpected{
            win32_error("removing the Ctrl+Alt+Del policy", static_cast<std::uint32_t>(status))
        };
    }
    return {};
}

/// Removes our note's key once nothing is left in it (writing the note created it).
[[nodiscard]] Status remove_key_if_empty(HKEY root, const std::wstring& key) {
    wil::unique_hkey handle;
    LSTATUS status = RegOpenKeyExW(root, key.c_str(), 0, KEY_READ, handle.put());
    if (status == ERROR_FILE_NOT_FOUND) {
        return {};
    }
    DWORD subkeys = 0;
    DWORD values = 0;
    if (status == ERROR_SUCCESS) {
        status = RegQueryInfoKeyW(
            handle.get(),
            nullptr,
            nullptr,
            nullptr,
            &subkeys,
            nullptr,
            nullptr,
            &values,
            nullptr,
            nullptr,
            nullptr,
            nullptr
        );
    }
    if (status == ERROR_SUCCESS && subkeys == 0 && values == 0) {
        status = RegDeleteKeyExW(root, key.c_str(), 0, 0);
    }
    if (status != ERROR_SUCCESS) {
        constexpr const char* k_action = "removing the Ctrl+Alt+Del note";
        return std::unexpected{win32_error(k_action, static_cast<std::uint32_t>(status))};
    }
    return {};
}

} // namespace

SasPolicyKeys system_sas_policy_keys() {
    return SasPolicyKeys{
        .root = HKEY_LOCAL_MACHINE,
        .policy = LR"(SOFTWARE\Microsoft\Windows\CurrentVersion\Policies\System)",
        .backup = LR"(SOFTWARE\Viewport)",
    };
}

Status allow_software_sas(const SasPolicyKeys& keys) {
    const auto current = read(keys.root, keys.policy, k_value);
    const auto noted = read(keys.root, keys.backup, k_previous);
    if (!current) {
        return std::unexpected{current.error()};
    }
    if (!noted) {
        return std::unexpected{noted.error()};
    }
    // A note already there holds the real original: a crashed run's change is still in place.
    if (!*noted) {
        if (auto kept = write(keys.root, keys.backup, k_previous, current->value_or(k_absent));
            !kept) {
            return kept;
        }
    }
    const DWORD before = current->value_or(0);
    return write(keys.root, keys.policy, k_value, before | k_services);
}

Status restore_software_sas(const SasPolicyKeys& keys) {
    const auto noted = read(keys.root, keys.backup, k_previous);
    if (!noted) {
        return std::unexpected{noted.error()};
    }
    if (!*noted) {
        return {};
    }
    const DWORD previous = **noted;
    const Status restored = previous == k_absent ? remove(keys.root, keys.policy, k_value)
                                                 : write(keys.root, keys.policy, k_value, previous);
    if (!restored) {
        return restored;
    }
    if (auto removed = remove(keys.root, keys.backup, k_previous); !removed) {
        return removed;
    }
    return remove_key_if_empty(keys.root, keys.backup);
}

} // namespace viewport::host::service

#include "host/service/staging.hpp"

#include <windows.h>

#include <aclapi.h>
#include <sddl.h>
#include <shlobj.h>

#include <wil/resource.h>

#include <algorithm>
#include <cstddef>
#include <exception>
#include <filesystem>
#include <format>
#include <string>
#include <system_error>

#include "common/error.hpp"
#include "common/log.hpp"
#include "host/ipc/identity.hpp"

namespace viewport::host::service {

namespace {

constexpr std::size_t k_suffix_bytes = 16;

[[nodiscard]] Result<std::wstring> security_text(StagingAccess access) {
    const std::wstring text = L"D:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)";
    if (access == StagingAccess::Administrators) {
        return L"O:BA" + text;
    }
    const auto sid = ipc::current_user_sid();
    if (!sid) {
        return std::unexpected{sid.error()};
    }
    return text + std::format(L"(A;OICI;FA;;;{})", *sid);
}

/// True if the folder belongs to someone who is allowed to have made it.
[[nodiscard]] bool trusted_owner(const std::filesystem::path& folder, StagingAccess access) {
    PSID owner = nullptr;
    wil::unique_hlocal_security_descriptor descriptor;
    if (GetNamedSecurityInfoW(
            folder.c_str(),
            SE_FILE_OBJECT,
            OWNER_SECURITY_INFORMATION,
            &owner,
            nullptr,
            nullptr,
            nullptr,
            &descriptor
        )
        != ERROR_SUCCESS) {
        return false;
    }
    if (IsWellKnownSid(owner, WinBuiltinAdministratorsSid) != FALSE
        || IsWellKnownSid(owner, WinLocalSystemSid) != FALSE) {
        return true;
    }
    if (access != StagingAccess::CurrentUser) {
        return false;
    }
    const auto user = ipc::current_user_sid();
    wil::unique_hlocal_string text;
    return user && ConvertSidToStringSidW(owner, &text) != FALSE && *user == text.get();
}

[[nodiscard]] bool is_staging_name(const std::wstring& name) {
    if (name.size() != k_staging_prefix.size() + (2 * k_suffix_bytes)
        || !name.starts_with(k_staging_prefix)) {
        return false;
    }
    return std::ranges::all_of(name.substr(k_staging_prefix.size()), [](wchar_t digit) {
        return (digit >= L'0' && digit <= L'9') || (digit >= L'a' && digit <= L'f');
    });
}

/// Removes one staging folder: its files and itself, never anything deeper.
[[nodiscard]] bool remove_stage(const std::filesystem::path& folder) {
    std::error_code error;
    for (std::filesystem::directory_iterator entry{folder, error}, end; !error && entry != end;
         entry.increment(error)) {
        if (!entry->is_directory(error)) {
            DeleteFileW(entry->path().c_str());
        }
    }
    return RemoveDirectoryW(folder.c_str()) != FALSE;
}

} // namespace

Result<std::filesystem::path> program_data_directory() {
    wil::unique_cotaskmem_string path;
    const HRESULT result =
        SHGetKnownFolderPath(FOLDERID_ProgramData, KF_FLAG_DEFAULT, nullptr, path.put());
    if (FAILED(result)) {
        return std::unexpected{hresult_error("Locating %ProgramData%", result)};
    }
    return std::filesystem::path{path.get()};
}

Result<std::filesystem::path> stage_executable(
    const std::filesystem::path& source, const std::filesystem::path& root, StagingAccess access
) {
    const auto text = security_text(access);
    const auto suffix = ipc::random_hex(k_suffix_bytes);
    if (!text) {
        return std::unexpected{text.error()};
    }
    if (!suffix) {
        return std::unexpected{suffix.error()};
    }
    wil::unique_hlocal_security_descriptor descriptor;
    if (ConvertStringSecurityDescriptorToSecurityDescriptorW(
            text->c_str(), SDDL_REVISION_1, &descriptor, nullptr
        )
        == FALSE) {
        return std::unexpected{last_win32_error("building the staging folder's permissions")};
    }
    SECURITY_ATTRIBUTES attributes{
        .nLength = sizeof(SECURITY_ATTRIBUTES),
        .lpSecurityDescriptor = descriptor.get(),
        .bInheritHandle = FALSE,
    };
    const std::filesystem::path folder = root / (std::wstring{k_staging_prefix} + *suffix);
    // Fails if the folder exists, so it is certainly ours and has these permissions.
    if (CreateDirectoryW(folder.c_str(), &attributes) == FALSE) {
        return std::unexpected{last_win32_error("creating the staging folder")};
    }
    std::filesystem::path copy = folder / source.filename();
    if (CopyFileW(source.c_str(), copy.c_str(), TRUE) == FALSE) {
        const Error error = last_win32_error("copying the host into the staging folder");
        RemoveDirectoryW(folder.c_str());
        return std::unexpected{error};
    }
    return copy;
}

std::size_t remove_stale_stages(const std::filesystem::path& root, StagingAccess access) noexcept {
    std::size_t removed = 0;
    try {
        std::error_code error;
        for (std::filesystem::directory_iterator entry{root, error}, end; !error && entry != end;
             entry.increment(error)) {
            const std::filesystem::path& folder = entry->path();
            const DWORD attributes = GetFileAttributesW(folder.c_str());
            // A junction is never followed: it could point anywhere.
            if (!is_staging_name(folder.filename().native())
                || attributes == INVALID_FILE_ATTRIBUTES
                || (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0
                || !trusted_owner(folder, access)) {
                continue;
            }
            removed += remove_stage(folder) ? 1U : 0U;
        }
    } catch (const std::exception& failure) {
        log::warning("could not clear old staging folders: {}", failure.what());
    }
    return removed;
}

} // namespace viewport::host::service

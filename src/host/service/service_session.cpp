#include "host/service/service_session.hpp"

#include <windows.h>

#include <array>
#include <exception>
#include <filesystem>
#include <format>
#include <memory>
#include <string>
#include <utility>

#include "common/error.hpp"
#include "common/log.hpp"
#include "host/service/sas_policy.hpp"
#include "host/service/service_control.hpp"
#include "host/service/staging.hpp"

namespace viewport::host::service {

namespace {

/// Removes the service, then every staging folder.
void remove_everything() {
    if (auto removed = remove_service(k_service_name); !removed) {
        log::warning("could not remove the service: {}", removed.error().describe());
    }
    // A service that was killed leaves the policy changed.
    if (auto restored = restore_software_sas(system_sas_policy_keys()); !restored) {
        log::warning("policy not restored: {}", restored.error().describe());
    }
    if (const auto root = program_data_directory()) {
        remove_stale_stages(*root, StagingAccess::Administrators);
    }
}

} // namespace

Result<std::unique_ptr<ServiceSession>>
ServiceSession::start(const std::filesystem::path& executable, const std::wstring& pipe_name) {
    remove_everything();
    const auto root = program_data_directory();
    if (!root) {
        return std::unexpected{root.error()};
    }
    auto staged = stage_executable(executable, *root, StagingAccess::Administrators);
    if (!staged) {
        return std::unexpected{std::move(staged.error())};
    }
    const std::array arguments{std::to_wstring(GetCurrentProcessId()), pipe_name};
    if (auto started = install_and_start(
            k_service_name, std::format(LR"("{}" --service)", staged->native()), arguments
        );
        !started) {
        remove_everything();
        return std::unexpected{std::move(started.error())};
    }
    log::info("temporary service started");
    // Private constructor, so std::make_unique cannot be used.
    return std::unique_ptr<ServiceSession>{new ServiceSession{std::move(*staged)}};
}

ServiceSession::~ServiceSession() {
    try {
        remove_everything();
        log::info("temporary service removed");
    } catch (const std::exception& failure) {
        log::error("could not remove the temporary service: {}", failure.what());
    }
}

} // namespace viewport::host::service

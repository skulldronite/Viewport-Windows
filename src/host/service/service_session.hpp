// The window's hold on the temporary service: staged, installed and started while this object
// lives, then removed again.

#pragma once

#include <filesystem>
#include <memory>
#include <string>
#include <utility>

#include "common/error.hpp"

namespace viewport::host::service {

class ServiceSession {
public:
    /// Clears what a crashed run left behind, stages `executable` and starts the service from
    /// the copy. Needs Administrators; call with only one host running on the PC.
    [[nodiscard]] static Result<std::unique_ptr<ServiceSession>>
    start(const std::filesystem::path& executable, const std::wstring& pipe_name);

    ServiceSession(const ServiceSession&) = delete;
    ServiceSession& operator=(const ServiceSession&) = delete;
    ServiceSession(ServiceSession&&) = delete;
    ServiceSession& operator=(ServiceSession&&) = delete;
    ~ServiceSession();

    /// The copy the service (and its agent) runs from.
    [[nodiscard]] const std::filesystem::path& staged_executable() const noexcept {
        return m_staged;
    }

private:
    explicit ServiceSession(std::filesystem::path staged) noexcept : m_staged{std::move(staged)} {}

    std::filesystem::path m_staged;
};

} // namespace viewport::host::service

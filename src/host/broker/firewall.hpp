// A temporary Windows Firewall rule letting clients on the local network reach the host.
//
// Added through the firewall's COM API (no batch scripts), scoped to the host executable, the
// Viewport port and remote addresses on the local subnet, for TCP and UDP. The rule is removed
// when the FirewallRule is destroyed; rules left behind by a crash are removed by the next
// add(). Requires administrator rights and an initialised COM apartment on the calling thread.

#pragma once

#include <cstdint>
#include <filesystem>
#include <utility>

#include "common/error.hpp"

namespace viewport::host {

class FirewallRule {
public:
    /// Removes any stale Viewport rules, then adds fresh ones for `program` on `port`.
    [[nodiscard]] static Result<FirewallRule>
    add(const std::filesystem::path& program, std::uint16_t port);

    /// Removes every rule Viewport has added (also those from earlier, crashed runs).
    [[nodiscard]] static Status remove_all();

    FirewallRule(const FirewallRule&) = delete;
    FirewallRule& operator=(const FirewallRule&) = delete;
    FirewallRule(FirewallRule&& other) noexcept : m_active{std::exchange(other.m_active, false)} {}
    FirewallRule& operator=(FirewallRule&& other) noexcept;
    ~FirewallRule();

private:
    FirewallRule() noexcept = default;

    bool m_active = false;
};

} // namespace viewport::host

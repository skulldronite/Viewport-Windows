// IPv4 addresses and endpoints.
//
// Viewport is LAN-only and the user types the host's address by hand, so only IPv4 dotted
// decimal is supported; parsing is strict so a typo is reported rather than reinterpreted.

#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "common/error.hpp"

namespace viewport::net {

/// First octet of the loopback network 127.0.0.0/8.
inline constexpr std::uint8_t k_loopback_network = 127;

struct Ipv4Address {
    std::array<std::uint8_t, 4> octets{};

    [[nodiscard]] static constexpr Ipv4Address loopback() noexcept {
        return Ipv4Address{.octets = {k_loopback_network, 0, 0, 1}};
    }

    [[nodiscard]] constexpr bool is_loopback() const noexcept {
        return octets.front() == k_loopback_network;
    }

    bool operator==(const Ipv4Address&) const = default;
};

struct Endpoint {
    Ipv4Address address;
    std::uint16_t port = 0;

    bool operator==(const Endpoint&) const = default;
};

/// Which local interfaces a listening socket accepts traffic on.
enum class BindScope : std::uint8_t {
    AnyInterface, ///< 0.0.0.0: reachable from the LAN.
    LoopbackOnly, ///< 127.0.0.1: this PC only (used by tests).
};

[[nodiscard]] constexpr Ipv4Address bind_address(BindScope scope) noexcept {
    return scope == BindScope::LoopbackOnly ? Ipv4Address::loopback() : Ipv4Address{};
}

/// Parses "192.168.1.20": exactly four decimal octets 0-255, no leading zeros (so "010" cannot
/// be mistaken for octal), surrounding spaces ignored.
[[nodiscard]] std::optional<Ipv4Address> parse_ipv4(std::string_view text);

[[nodiscard]] std::string to_string(const Ipv4Address& address);
[[nodiscard]] std::string to_string(const Endpoint& endpoint);

/// An IPv4 address assigned to one of this PC's network adapters.
struct LocalAddress {
    Ipv4Address address;
    std::string adapter_name; ///< e.g. "Ethernet" or "Wi-Fi"
    /// True for adapters with a default gateway (a router): the real LAN connections. Virtual
    /// adapters such as WSL's or Hyper-V's usually have none.
    bool has_gateway = false;
};

/// The addresses worth showing the user: those with a gateway, or all if none has one.
[[nodiscard]] std::vector<LocalAddress> preferred_addresses(const std::vector<LocalAddress>& all);

/// The IPv4 addresses of every adapter that is up, excluding loopback. Requires Winsock.
[[nodiscard]] Result<std::vector<LocalAddress>> local_ipv4_addresses();

} // namespace viewport::net

#include "net/endpoint.hpp"

#include <winsock2.h>
#include <ws2tcpip.h>

#include <iphlpapi.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common/error.hpp"
#include "common/text.hpp"
#include "net/detail/sockaddr.hpp"

namespace viewport::net {

namespace {

constexpr unsigned k_max_octet = 255;
constexpr std::size_t k_max_octet_digits = 3;
constexpr unsigned k_radix = 10;
constexpr ULONG k_initial_adapter_buffer = 16U * 1024U;
constexpr int k_adapter_query_attempts = 4;

[[nodiscard]] std::string_view trim_spaces(std::string_view text) noexcept {
    while (!text.empty() && text.front() == ' ') {
        text.remove_prefix(1);
    }
    while (!text.empty() && text.back() == ' ') {
        text.remove_suffix(1);
    }
    return text;
}

[[nodiscard]] std::optional<std::uint8_t> parse_octet(std::string_view digits) noexcept {
    if (digits.empty() || digits.size() > k_max_octet_digits) {
        return std::nullopt;
    }
    if (digits.size() > 1 && digits.front() == '0') {
        return std::nullopt;
    }
    unsigned value = 0;
    for (const char digit : digits) {
        if (digit < '0' || digit > '9') {
            return std::nullopt;
        }
        value = value * k_radix + static_cast<unsigned>(digit - '0');
    }
    if (value > k_max_octet) {
        return std::nullopt;
    }
    return static_cast<std::uint8_t>(value);
}

/// Calls GetAdaptersAddresses, growing the buffer as the API asks.
[[nodiscard]] Result<std::vector<std::byte>> query_adapters() {
    constexpr ULONG k_flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST
                              | GAA_FLAG_SKIP_DNS_SERVER | GAA_FLAG_INCLUDE_GATEWAYS;
    ULONG size = k_initial_adapter_buffer;
    for (int attempt = 0; attempt < k_adapter_query_attempts; ++attempt) {
        std::vector<std::byte> buffer(size);
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): API fills raw storage.
        auto* adapters = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data());
        const ULONG result = GetAdaptersAddresses(AF_INET, k_flags, nullptr, adapters, &size);
        if (result == ERROR_SUCCESS) {
            return buffer;
        }
        if (result != ERROR_BUFFER_OVERFLOW) {
            return std::unexpected{win32_error("GetAdaptersAddresses", result)};
        }
    }
    return make_unexpected(ErrorKind::Internal, "adapter list kept changing size");
}

} // namespace

std::optional<Ipv4Address> parse_ipv4(std::string_view text) {
    text = trim_spaces(text);
    Ipv4Address address;
    for (std::size_t index = 0; index < address.octets.size(); ++index) {
        const std::size_t dot = text.find('.');
        const bool last = index + 1 == address.octets.size();
        if (last != (dot == std::string_view::npos)) {
            return std::nullopt;
        }
        const auto octet = parse_octet(text.substr(0, dot));
        if (!octet) {
            return std::nullopt;
        }
        address.octets.at(index) = *octet;
        text = last ? std::string_view{} : text.substr(dot + 1);
    }
    return address;
}

std::string to_string(const Ipv4Address& address) {
    const auto& octets = address.octets;
    return std::format("{}.{}.{}.{}", octets.at(0), octets.at(1), octets.at(2), octets.at(3));
}

std::string to_string(const Endpoint& endpoint) {
    return std::format("{}:{}", to_string(endpoint.address), endpoint.port);
}

Result<std::vector<LocalAddress>> local_ipv4_addresses() {
    auto buffer = query_adapters();
    if (!buffer) {
        return std::unexpected{std::move(buffer.error())};
    }

    std::vector<LocalAddress> addresses;
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): filled by the API above.
    const auto* adapter = reinterpret_cast<const IP_ADAPTER_ADDRESSES*>(buffer->data());
    for (; adapter != nullptr; adapter = adapter->Next) {
        if (adapter->OperStatus != IfOperStatusUp || adapter->IfType == IF_TYPE_SOFTWARE_LOOPBACK) {
            continue;
        }
        const std::string name = to_utf8(adapter->FriendlyName).value_or("Network adapter");
        const bool has_gateway = adapter->FirstGatewayAddress != nullptr;
        for (const auto* unicast = adapter->FirstUnicastAddress; unicast != nullptr;
             unicast = unicast->Next) {
            const auto endpoint = detail::from_socket_address(unicast->Address);
            if (endpoint && !endpoint->address.is_loopback()) {
                addresses.push_back(
                    LocalAddress{
                        .address = endpoint->address,
                        .adapter_name = name,
                        .has_gateway = has_gateway,
                    }
                );
            }
        }
    }
    return addresses;
}

std::vector<LocalAddress> preferred_addresses(const std::vector<LocalAddress>& all) {
    std::vector<LocalAddress> routed;
    std::ranges::copy_if(all, std::back_inserter(routed), &LocalAddress::has_gateway);
    return routed.empty() ? all : routed;
}

} // namespace viewport::net

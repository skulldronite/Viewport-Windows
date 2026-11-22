#include "client/wifi_link.hpp"

#include <windows.h>

#include <wlanapi.h>

#include <algorithm>
#include <cstddef>
#include <format>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include "common/text.hpp"

namespace viewport::client {

namespace {

/// Frees memory the WLAN API returned.
struct WlanFree {
    void operator()(void* memory) const noexcept { WlanFreeMemory(memory); }
};
template <typename T>
using WlanPointer = std::unique_ptr<T, WlanFree>;

[[nodiscard]] std::string_view standard_name(DOT11_PHY_TYPE type) noexcept {
    switch (type) {
        case dot11_phy_type_ofdm:
            return "802.11a";
        case dot11_phy_type_hrdsss:
            return "802.11b";
        case dot11_phy_type_erp:
            return "802.11g";
        case dot11_phy_type_ht:
            return "802.11n";
        case dot11_phy_type_vht:
            return "802.11ac";
        default:
            return "other";
    }
}

/// A small fixed-size value of an interface (channel number, RSSI).
template <typename T>
[[nodiscard]] std::optional<T>
query_value(HANDLE handle, const GUID& interface_id, WLAN_INTF_OPCODE opcode) {
    DWORD size = 0;
    void* data = nullptr;
    if (WlanQueryInterface(handle, &interface_id, opcode, nullptr, &size, &data, nullptr)
        != ERROR_SUCCESS) {
        return std::nullopt;
    }
    const WlanPointer<void> owned{data};
    if (size < sizeof(T)) {
        return std::nullopt;
    }
    return *static_cast<const T*>(data);
}

[[nodiscard]] std::string interface_name(const WLAN_INTERFACE_INFO& info) {
    const std::span name{info.strInterfaceDescription};
    const auto end = std::ranges::find(name, L'\0');
    const auto length = static_cast<std::size_t>(end - name.begin());
    return to_utf8(std::wstring_view{name.data(), length}).value_or("Wi-Fi");
}

} // namespace

std::unique_ptr<WifiLink> WifiLink::open() {
    constexpr DWORD k_client_version = 2; // Windows Vista and later
    DWORD negotiated = 0;
    HANDLE handle = nullptr;
    if (WlanOpenHandle(k_client_version, nullptr, &negotiated, &handle) != ERROR_SUCCESS) {
        return nullptr;
    }
    // Private constructor, so std::make_unique cannot be used.
    return std::unique_ptr<WifiLink>{new WifiLink{UniqueWlan{handle}}};
}

std::string WifiLink::describe() const {
    WLAN_INTERFACE_INFO_LIST* raw_list = nullptr;
    if (WlanEnumInterfaces(m_handle.get(), nullptr, &raw_list) != ERROR_SUCCESS) {
        return "Wi-Fi interfaces unavailable";
    }
    const WlanPointer<WLAN_INTERFACE_INFO_LIST> list{raw_list};
    // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-array-to-pointer-decay): WLAN API's C array
    const std::span interfaces{list->InterfaceInfo, list->dwNumberOfItems};
    for (const WLAN_INTERFACE_INFO& info : interfaces) {
        if (info.isState != wlan_interface_state_connected) {
            continue;
        }
        DWORD size = 0;
        void* data = nullptr;
        if (WlanQueryInterface(
                m_handle.get(),
                &info.InterfaceGuid,
                wlan_intf_opcode_current_connection,
                nullptr,
                &size,
                &data,
                nullptr
            )
            != ERROR_SUCCESS) {
            continue;
        }
        const WlanPointer<void> owned{data};
        if (size < sizeof(WLAN_CONNECTION_ATTRIBUTES)) {
            continue;
        }
        const auto& association =
            static_cast<const WLAN_CONNECTION_ATTRIBUTES*>(data)->wlanAssociationAttributes;
        const auto channel =
            query_value<ULONG>(m_handle.get(), info.InterfaceGuid, wlan_intf_opcode_channel_number);
        const auto rssi =
            query_value<LONG>(m_handle.get(), info.InterfaceGuid, wlan_intf_opcode_rssi);
        constexpr ULONG k_kbps_per_mbps = 1000;
        return std::format(
            "{}: {}, channel {}, signal {}% (RSSI {} dBm), receive {} Mbps, send {} Mbps",
            interface_name(info),
            standard_name(association.dot11PhyType),
            channel ? std::to_string(*channel) : "?",
            association.wlanSignalQuality,
            rssi ? std::to_string(*rssi) : "?",
            association.ulRxRate / k_kbps_per_mbps,
            association.ulTxRate / k_kbps_per_mbps
        );
    }
    return "no connected Wi-Fi interface (wired?)";
}

} // namespace viewport::client

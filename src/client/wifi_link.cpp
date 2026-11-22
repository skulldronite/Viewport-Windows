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
#include <vector>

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

/// "on", "off" or "unknown".
[[nodiscard]] std::string_view describe_flag(const std::optional<BOOL>& flag) noexcept {
    if (!flag) {
        return "unknown";
    }
    return *flag != FALSE ? "on" : "off";
}

/// Sets a BOOL setting of an interface; returns the WLAN API's error code.
[[nodiscard]] DWORD
set_flag(HANDLE handle, const GUID& interface_id, WLAN_INTF_OPCODE opcode, bool value) {
    BOOL flag = value ? TRUE : FALSE;
    return WlanSetInterface(handle, &interface_id, opcode, sizeof(flag), &flag, nullptr);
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

WifiLink::~WifiLink() {
    for (const Tuned& tuned : m_tuned) {
        // Best effort: closing the handle (just after) makes Windows undo them anyway.
        static_cast<void>(set_flag(
            m_handle.get(), tuned.interface_id, wlan_intf_opcode_media_streaming_mode, false
        ));
        static_cast<void>(set_flag(
            m_handle.get(),
            tuned.interface_id,
            wlan_intf_opcode_background_scan_enabled,
            tuned.scan_was_enabled
        ));
    }
}

std::string WifiLink::tune_for_streaming() {
    WLAN_INTERFACE_INFO_LIST* raw_list = nullptr;
    if (WlanEnumInterfaces(m_handle.get(), nullptr, &raw_list) != ERROR_SUCCESS) {
        return "not tuned: Wi-Fi interfaces unavailable";
    }
    const WlanPointer<WLAN_INTERFACE_INFO_LIST> list{raw_list};
    // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-array-to-pointer-decay): WLAN API's C array
    const std::span interfaces{list->InterfaceInfo, list->dwNumberOfItems};
    std::string result;
    for (const WLAN_INTERFACE_INFO& info : interfaces) {
        if (info.isState != wlan_interface_state_connected) {
            continue;
        }
        const auto scanning = query_value<BOOL>(
            m_handle.get(), info.InterfaceGuid, wlan_intf_opcode_background_scan_enabled
        );
        const DWORD scan = set_flag(
            m_handle.get(), info.InterfaceGuid, wlan_intf_opcode_background_scan_enabled, false
        );
        const DWORD streaming = set_flag(
            m_handle.get(), info.InterfaceGuid, wlan_intf_opcode_media_streaming_mode, true
        );
        if (scan == ERROR_SUCCESS || streaming == ERROR_SUCCESS) {
            m_tuned.push_back(
                Tuned{
                    .interface_id = info.InterfaceGuid,
                    .scan_was_enabled = !scanning || *scanning != FALSE,
                }
            );
        }
        result += std::format(
            "{}{}: background scan off {} (was {}), media streaming mode {}",
            result.empty() ? "" : "; ",
            interface_name(info),
            scan == ERROR_SUCCESS ? "ok" : std::format("failed ({})", scan),
            describe_flag(scanning),
            streaming == ERROR_SUCCESS ? "on" : std::format("failed ({})", streaming)
        );
    }
    return result.empty() ? "not tuned: no connected Wi-Fi interface" : result;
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

// Reads the laptop's Wi-Fi link quality through the WLAN API (signal, RSSI, link rates, channel,
// standard), for the periodic diagnostics: a weak or busy 2.4 GHz link shows up here.

#pragma once

#include <windows.h>

#include <wlanapi.h>

#include <wil/resource.h>

#include <memory>
#include <string>

namespace viewport::client {

class WifiLink {
public:
    /// nullptr if the WLAN service is not available (e.g. no Wi-Fi hardware).
    [[nodiscard]] static std::unique_ptr<WifiLink> open();

    /// One line about the first connected Wi-Fi interface, or why there is none.
    [[nodiscard]] std::string describe() const;

private:
    static void close(HANDLE handle) noexcept { WlanCloseHandle(handle, nullptr); }
    using UniqueWlan = wil::unique_any<HANDLE, decltype(&close), close>;

    explicit WifiLink(UniqueWlan handle) noexcept : m_handle{std::move(handle)} {}

    UniqueWlan m_handle;
};

} // namespace viewport::client

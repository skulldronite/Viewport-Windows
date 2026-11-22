// The laptop's Wi-Fi link, through the WLAN API.
//
// Reads its quality (signal, RSSI, link rates, channel, standard) for the periodic diagnostics,
// and tunes it for streaming while a session runs: Windows' background scans (which briefly take
// the radio off the channel, stalling traffic for hundreds of milliseconds) are switched off, and
// media streaming mode is switched on. Both settings belong to our WLAN handle: they are undone
// when this object goes (and by Windows itself if the process ends without that). The side effect,
// accepted by the user: no roaming to another access point during a session.

#pragma once

#include <windows.h>

#include <wlanapi.h>

#include <wil/resource.h>

#include <memory>
#include <string>
#include <vector>

namespace viewport::client {

class WifiLink {
public:
    /// nullptr if the WLAN service is not available (e.g. no Wi-Fi hardware).
    [[nodiscard]] static std::unique_ptr<WifiLink> open();

    WifiLink(const WifiLink&) = delete;
    WifiLink& operator=(const WifiLink&) = delete;
    WifiLink(WifiLink&&) = delete;
    WifiLink& operator=(WifiLink&&) = delete;
    /// Undoes tune_for_streaming().
    ~WifiLink();

    /// One line about the first connected Wi-Fi interface, or why there is none.
    [[nodiscard]] std::string describe() const;

    /// Applies the streaming settings to every connected interface; returns what happened, for
    /// the log. Call once.
    [[nodiscard]] std::string tune_for_streaming();

private:
    /// An interface we changed, and its background-scan setting before.
    struct Tuned {
        GUID interface_id{};
        bool scan_was_enabled = true;
    };

    static void close(HANDLE handle) noexcept { WlanCloseHandle(handle, nullptr); }
    using UniqueWlan = wil::unique_any<HANDLE, decltype(&close), close>;

    explicit WifiLink(UniqueWlan handle) noexcept : m_handle{std::move(handle)} {}

    UniqueWlan m_handle;
    std::vector<Tuned> m_tuned;
};

} // namespace viewport::client

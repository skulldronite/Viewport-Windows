#include "host/display/display_mode.hpp"

#include <format>
#include <vector>

namespace viewport::host {

namespace {

constexpr std::uint32_t k_preferred_frequency = 60; // the stream's frame rate

[[nodiscard]] DEVMODEW empty_mode() noexcept {
    DEVMODEW mode{};
    mode.dmSize = sizeof(mode);
    return mode;
}

[[nodiscard]] std::vector<DisplayMode> offered_modes(const std::wstring& device) {
    std::vector<DisplayMode> modes;
    DEVMODEW mode = empty_mode();
    for (DWORD index = 0; EnumDisplaySettingsW(device.c_str(), index, &mode) != FALSE; ++index) {
        modes.push_back(
            DisplayMode{
                .width = mode.dmPelsWidth,
                .height = mode.dmPelsHeight,
                .frequency = mode.dmDisplayFrequency,
            }
        );
    }
    return modes;
}

[[nodiscard]] Status check_change(LONG result) {
    if (result == DISP_CHANGE_SUCCESSFUL) {
        return {};
    }
    return make_unexpected(
        ErrorKind::Unsupported,
        std::format("Windows refused to change the screen resolution (code {}).", result)
    );
}

} // namespace

std::optional<DisplayMode> choose_mode(
    std::span<const DisplayMode> offered, std::uint32_t width, std::uint32_t height
) noexcept {
    std::optional<DisplayMode> best;
    for (const DisplayMode& mode : offered) {
        if (mode.width != width || mode.height != height) {
            continue;
        }
        if (mode.frequency == k_preferred_frequency) {
            return mode;
        }
        if (!best || mode.frequency > best->frequency) {
            best = mode;
        }
    }
    return best;
}

Result<std::wstring> primary_display_name() {
    DISPLAY_DEVICEW device{};
    device.cb = sizeof(device);
    for (DWORD index = 0; EnumDisplayDevicesW(nullptr, index, &device, 0) != FALSE; ++index) {
        if ((device.StateFlags & DISPLAY_DEVICE_PRIMARY_DEVICE) != 0) {
            return std::wstring{&device.DeviceName[0]};
        }
    }
    return make_unexpected(ErrorKind::Unsupported, "This PC has no primary display.");
}

Status set_display_mode(const std::wstring& device, std::uint32_t width, std::uint32_t height) {
    const auto chosen = choose_mode(offered_modes(device), width, height);
    if (!chosen) {
        return make_unexpected(
            ErrorKind::Unsupported,
            std::format("This PC's screen does not offer {} x {}.", width, height)
        );
    }
    DEVMODEW mode = empty_mode();
    mode.dmPelsWidth = chosen->width;
    mode.dmPelsHeight = chosen->height;
    mode.dmDisplayFrequency = chosen->frequency;
    mode.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_DISPLAYFREQUENCY;
    // CDS_FULLSCREEN: temporary, so Windows itself undoes it if this process dies.
    return check_change(
        ChangeDisplaySettingsExW(device.c_str(), &mode, nullptr, CDS_FULLSCREEN, nullptr)
    );
}

Status restore_display_mode(const std::wstring& device) {
    return check_change(ChangeDisplaySettingsExW(device.c_str(), nullptr, nullptr, 0, nullptr));
}

} // namespace viewport::host

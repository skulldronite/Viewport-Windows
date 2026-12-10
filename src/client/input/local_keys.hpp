// Keys this laptop keeps for itself instead of sending them to the PC.
//
// Volume keys (and mute) change what the user hears. While the PC's sound plays on this laptop,
// that is the laptop's own volume, so they stay here. Without sound from the PC they go to the
// PC, as every other key does, and change its volume.

#pragma once

#include <windows.h>

namespace viewport::client {

[[nodiscard]] constexpr bool is_volume_key(WPARAM virtual_key) noexcept {
    return virtual_key == VK_VOLUME_MUTE || virtual_key == VK_VOLUME_DOWN
           || virtual_key == VK_VOLUME_UP;
}

} // namespace viewport::client

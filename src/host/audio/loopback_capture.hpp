// Records what the PC is playing ("loopback" of the default output device), the way browsers
// capture system sound for screen sharing. On most PCs the output's own volume and mute act
// after this point, so muting the PC does not silence the laptop.
//
// Windows converts the device's format to Viewport's (48 kHz stereo float), whatever the device
// uses. When nothing plays at all, Windows delivers nothing; read() then simply returns no
// samples.
//
// Use it on one thread with COM initialised (multithreaded apartment).

#pragma once

#include <windows.h>

#include <audioclient.h>

#include <wil/com.h>

#include <vector>

#include "common/error.hpp"

namespace viewport::host {

class LoopbackCapture {
public:
    /// Starts capturing from the current default output device.
    [[nodiscard]] static Result<LoopbackCapture> open();

    /// Appends every sample captured since the last call to `samples` (interleaved stereo).
    /// Fails if the device went away (unplugged, disabled); open a new capture then.
    [[nodiscard]] Status read(std::vector<float>& samples);

private:
    LoopbackCapture(
        wil::com_ptr_nothrow<IAudioClient> client, wil::com_ptr_nothrow<IAudioCaptureClient> capture
    ) noexcept;

    wil::com_ptr_nothrow<IAudioClient> m_client;
    wil::com_ptr_nothrow<IAudioCaptureClient> m_capture;
};

} // namespace viewport::host

// What the host's capture and the client's playback share about Windows audio devices (WASAPI):
// the stream format, opening the default output device, and noticing when the default changes
// (headphones plugged in, a different device chosen in Windows' sound settings).
//
// Everything here needs COM on the calling thread (the audio threads use the multithreaded
// apartment).

#pragma once

#include <windows.h>

#include <audioclient.h>
#include <mmdeviceapi.h>
#include <mmreg.h>

#include <wil/com.h>

#include <memory>

#include "common/error.hpp"

namespace viewport::audio {

/// Viewport's audio as WASAPI sees it: 48 kHz, stereo, 32-bit float.
[[nodiscard]] WAVEFORMATEXTENSIBLE stream_format() noexcept;

/// True if `format` is exactly stream_format() (so no conversion is needed).
[[nodiscard]] bool is_stream_format(const WAVEFORMATEX& format) noexcept;

/// The default output device ("speakers") for multimedia.
[[nodiscard]] Result<wil::com_ptr_nothrow<IMMDevice>> default_render_device();

/// Activates an IAudioClient on `device`.
[[nodiscard]] Result<wil::com_ptr_nothrow<IAudioClient>> activate_client(IMMDevice& device);

/// Notices changes of the default output device. Windows calls it on its own thread; the audio
/// thread asks take_change() each time round its loop.
class DefaultDeviceWatcher {
public:
    [[nodiscard]] static Result<std::unique_ptr<DefaultDeviceWatcher>> start();

    DefaultDeviceWatcher(const DefaultDeviceWatcher&) = delete;
    DefaultDeviceWatcher& operator=(const DefaultDeviceWatcher&) = delete;
    DefaultDeviceWatcher(DefaultDeviceWatcher&&) = delete;
    DefaultDeviceWatcher& operator=(DefaultDeviceWatcher&&) = delete;
    ~DefaultDeviceWatcher();

    /// True once after each change of the default output device.
    [[nodiscard]] bool take_change() noexcept;

private:
    class Client;

    DefaultDeviceWatcher(
        wil::com_ptr_nothrow<IMMDeviceEnumerator> enumerator, wil::com_ptr_nothrow<Client> client
    ) noexcept;

    wil::com_ptr_nothrow<IMMDeviceEnumerator> m_enumerator;
    wil::com_ptr_nothrow<Client> m_client;
};

} // namespace viewport::audio

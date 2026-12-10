// Plays sound on the laptop's default output device with as little delay as Windows allows.
//
// If the device already runs at 48 kHz stereo float (most do), it asks for the device's
// smallest period (IAudioClient3; often well under 10 ms). Otherwise Windows converts the format
// and the usual 10 ms period applies. Windows signals event() whenever there is room for more
// sound; at most two periods are kept queued, so the device adds little delay.
//
// Use it on one thread with COM initialised (multithreaded apartment).

#pragma once

#include <windows.h>

#include <audioclient.h>

#include <wil/com.h>
#include <wil/resource.h>

#include <cstdint>
#include <span>

#include "common/error.hpp"

namespace viewport::client {

class AudioOutput {
public:
    /// Opens and starts the default output device.
    [[nodiscard]] static Result<AudioOutput> open();

    /// Signalled when the device has room for more sound.
    [[nodiscard]] HANDLE event() const noexcept { return m_event.get(); }

    /// Stereo pairs that may be written now. Fails if the device went away (open a new one).
    [[nodiscard]] Result<std::uint32_t> writable();

    /// Queues interleaved stereo samples (at most writable() pairs).
    [[nodiscard]] Status write(std::span<const float> samples);

    /// The device's period in stereo pairs (how much it takes at a time).
    [[nodiscard]] std::uint32_t period() const noexcept { return m_period; }

private:
    AudioOutput(
        wil::com_ptr_nothrow<IAudioClient> client,
        wil::com_ptr_nothrow<IAudioRenderClient> render,
        wil::unique_event_nothrow event,
        std::uint32_t buffer_size,
        std::uint32_t period
    ) noexcept;

    wil::com_ptr_nothrow<IAudioClient> m_client;
    wil::com_ptr_nothrow<IAudioRenderClient> m_render;
    wil::unique_event_nothrow m_event;
    std::uint32_t m_buffer_size; ///< Device buffer, in stereo pairs.
    std::uint32_t m_period;
};

} // namespace viewport::client

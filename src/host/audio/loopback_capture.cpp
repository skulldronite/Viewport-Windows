#include "host/audio/loopback_capture.hpp"

#include <windows.h>

#include <audioclient.h>

#include <wil/com.h>

#include <cstddef>
#include <span>
#include <utility>
#include <vector>

#include "audio/endpoint.hpp"
#include "common/error.hpp"
#include "protocol/constants.hpp"

namespace viewport::host {

namespace {

/// Windows' buffer: room for 200 ms, so a briefly delayed capture thread loses nothing. Sound is
/// still taken out as soon as it arrives, so this adds no delay.
constexpr REFERENCE_TIME k_buffer_duration = 2'000'000; // in 100 ns units

constexpr DWORD k_stream_flags = AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM
                                 | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;

} // namespace

LoopbackCapture::LoopbackCapture(
    wil::com_ptr_nothrow<IAudioClient> client, wil::com_ptr_nothrow<IAudioCaptureClient> capture
) noexcept
    : m_client{std::move(client)}, m_capture{std::move(capture)} {}

Result<LoopbackCapture> LoopbackCapture::open() {
    auto device = audio::default_render_device();
    if (!device) {
        return std::unexpected{std::move(device.error())};
    }
    auto client = audio::activate_client(**device);
    if (!client) {
        return std::unexpected{std::move(client.error())};
    }
    const WAVEFORMATEXTENSIBLE format = audio::stream_format();
    HRESULT result = (*client)->Initialize(
        AUDCLNT_SHAREMODE_SHARED, k_stream_flags, k_buffer_duration, 0, &format.Format, nullptr
    );
    if (FAILED(result)) {
        return std::unexpected{hresult_error("starting audio capture", result)};
    }
    wil::com_ptr_nothrow<IAudioCaptureClient> capture;
    result = (*client)->GetService(IID_PPV_ARGS(&capture));
    if (FAILED(result)) {
        return std::unexpected{hresult_error("starting audio capture", result)};
    }
    result = (*client)->Start();
    if (FAILED(result)) {
        return std::unexpected{hresult_error("starting audio capture", result)};
    }
    return LoopbackCapture{std::move(*client), std::move(capture)};
}

Status LoopbackCapture::read(std::vector<float>& samples) {
    for (;;) {
        UINT32 waiting = 0;
        HRESULT result = m_capture->GetNextPacketSize(&waiting);
        if (FAILED(result)) {
            return std::unexpected{hresult_error("reading captured audio", result)};
        }
        if (waiting == 0) {
            return {};
        }
        BYTE* data = nullptr;
        UINT32 frames = 0;
        DWORD flags = 0;
        result = m_capture->GetBuffer(&data, &frames, &flags, nullptr, nullptr);
        if (FAILED(result)) {
            return std::unexpected{hresult_error("reading captured audio", result)};
        }
        const std::size_t count = std::size_t{frames} * protocol::k_audio_channels;
        if ((flags & static_cast<DWORD>(AUDCLNT_BUFFERFLAGS_SILENT)) != 0 || data == nullptr) {
            samples.insert(samples.end(), count, 0.0F);
        } else {
            // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): float samples.
            const std::span values{reinterpret_cast<const float*>(data), count};
            samples.insert(samples.end(), values.begin(), values.end());
        }
        result = m_capture->ReleaseBuffer(frames);
        if (FAILED(result)) {
            return std::unexpected{hresult_error("reading captured audio", result)};
        }
    }
}

} // namespace viewport::host

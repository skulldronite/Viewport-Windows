#include "client/audio/audio_output.hpp"

#include <windows.h>

#include <audioclient.h>

#include <wil/com.h>
#include <wil/resource.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <span>
#include <utility>

#include "audio/endpoint.hpp"
#include "common/error.hpp"
#include "common/log.hpp"
#include "protocol/constants.hpp"

namespace viewport::client {

namespace {

constexpr std::uint32_t k_channels = protocol::k_audio_channels;
/// Periods of sound kept queued in the device: one playing, one ready.
constexpr std::uint32_t k_queued_periods = 2;
constexpr std::int64_t k_hundred_ns_per_second = 10'000'000;

struct Opened {
    wil::com_ptr_nothrow<IAudioClient> client;
    std::uint32_t period = 0; ///< Stereo pairs.
};

/// The device's own format is Viewport's: ask for its smallest period (Windows 10 and later).
[[nodiscard]] Result<Opened> open_low_latency(IMMDevice& device) {
    auto client = audio::activate_client(device);
    if (!client) {
        return std::unexpected{std::move(client.error())};
    }
    const auto client3 = client->try_query<IAudioClient3>();
    if (!client3) {
        return make_unexpected(ErrorKind::Unsupported, "no low-latency audio interface");
    }
    const WAVEFORMATEXTENSIBLE format = audio::stream_format();
    UINT32 default_period = 0;
    UINT32 fundamental = 0;
    UINT32 smallest = 0;
    UINT32 largest = 0;
    HRESULT result = client3->GetSharedModeEnginePeriod(
        &format.Format, &default_period, &fundamental, &smallest, &largest
    );
    if (FAILED(result)) {
        return std::unexpected{hresult_error("asking the audio period", result)};
    }
    result = client3->InitializeSharedAudioStream(
        AUDCLNT_STREAMFLAGS_EVENTCALLBACK, smallest, &format.Format, nullptr
    );
    if (FAILED(result)) {
        return std::unexpected{hresult_error("opening low-latency audio", result)};
    }
    return Opened{.client = std::move(*client), .period = smallest};
}

/// Any device: Windows converts Viewport's format to the device's, with its default period.
[[nodiscard]] Result<Opened> open_converted(IMMDevice& device) {
    auto client = audio::activate_client(device);
    if (!client) {
        return std::unexpected{std::move(client.error())};
    }
    const WAVEFORMATEXTENSIBLE format = audio::stream_format();
    constexpr DWORD k_flags = AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM
                              | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
    HRESULT result =
        (*client)->Initialize(AUDCLNT_SHAREMODE_SHARED, k_flags, 0, 0, &format.Format, nullptr);
    if (FAILED(result)) {
        return std::unexpected{hresult_error("opening audio output", result)};
    }
    REFERENCE_TIME period = 0;
    result = (*client)->GetDevicePeriod(&period, nullptr);
    if (FAILED(result)) {
        return std::unexpected{hresult_error("asking the audio period", result)};
    }
    return Opened{
        .client = std::move(*client),
        .period = static_cast<std::uint32_t>(
            period * protocol::k_audio_sample_rate / k_hundred_ns_per_second
        ),
    };
}

} // namespace

AudioOutput::AudioOutput(
    wil::com_ptr_nothrow<IAudioClient> client,
    wil::com_ptr_nothrow<IAudioRenderClient> render,
    wil::unique_event_nothrow event,
    std::uint32_t buffer_size,
    std::uint32_t period
) noexcept
    : m_client{std::move(client)},
      m_render{std::move(render)},
      m_event{std::move(event)},
      m_buffer_size{buffer_size},
      m_period{period} {}

Result<AudioOutput> AudioOutput::open() {
    auto device = audio::default_render_device();
    if (!device) {
        return std::unexpected{std::move(device.error())};
    }
    wil::unique_cotaskmem_ptr<WAVEFORMATEX> mix;
    {
        auto probe = audio::activate_client(**device);
        if (!probe) {
            return std::unexpected{std::move(probe.error())};
        }
        if (const HRESULT result = (*probe)->GetMixFormat(wil::out_param(mix)); FAILED(result)) {
            return std::unexpected{hresult_error("asking the audio format", result)};
        }
    }
    Result<Opened> opened = make_unexpected(ErrorKind::Unsupported, "not tried");
    if (audio::is_stream_format(*mix)) {
        opened = open_low_latency(**device);
        if (!opened) {
            log::info("low-latency audio unavailable: {}", opened.error().describe());
        }
    }
    if (!opened) {
        opened = open_converted(**device);
        if (!opened) {
            return std::unexpected{std::move(opened.error())};
        }
    }

    wil::unique_event_nothrow event;
    if (!event.try_create(wil::EventOptions::None, nullptr)) {
        return std::unexpected{last_win32_error("CreateEventW")};
    }
    IAudioClient& client = *opened->client;
    HRESULT result = client.SetEventHandle(event.get());
    if (FAILED(result)) {
        return std::unexpected{hresult_error("opening audio output", result)};
    }
    UINT32 buffer_size = 0;
    result = client.GetBufferSize(&buffer_size);
    if (FAILED(result)) {
        return std::unexpected{hresult_error("opening audio output", result)};
    }
    wil::com_ptr_nothrow<IAudioRenderClient> render;
    result = client.GetService(IID_PPV_ARGS(&render));
    if (FAILED(result)) {
        return std::unexpected{hresult_error("opening audio output", result)};
    }
    result = client.Start();
    if (FAILED(result)) {
        return std::unexpected{hresult_error("starting audio output", result)};
    }
    log::info("audio output: {} samples per period, buffer {}", opened->period, buffer_size);
    return AudioOutput{
        std::move(opened->client),
        std::move(render),
        std::move(event),
        buffer_size,
        std::max<std::uint32_t>(opened->period, 1),
    };
}

Result<std::uint32_t> AudioOutput::writable() {
    UINT32 padding = 0;
    if (const HRESULT result = m_client->GetCurrentPadding(&padding); FAILED(result)) {
        return std::unexpected{hresult_error("playing audio", result)};
    }
    const std::uint32_t limit = std::min(m_buffer_size, m_period * k_queued_periods);
    return padding >= limit ? 0 : limit - padding;
}

Status AudioOutput::write(std::span<const float> samples) {
    const auto pairs = static_cast<UINT32>(samples.size() / k_channels);
    if (pairs == 0) {
        return {};
    }
    BYTE* data = nullptr;
    HRESULT result = m_render->GetBuffer(pairs, &data);
    if (FAILED(result)) {
        return std::unexpected{hresult_error("playing audio", result)};
    }
    std::memcpy(data, samples.data(), std::size_t{pairs} * k_channels * sizeof(float));
    result = m_render->ReleaseBuffer(pairs, 0);
    if (FAILED(result)) {
        return std::unexpected{hresult_error("playing audio", result)};
    }
    return {};
}

} // namespace viewport::client

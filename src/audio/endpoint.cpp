#include "audio/endpoint.hpp"

#include <windows.h>

#include <audioclient.h>
#include <ksmedia.h>
#include <mmdeviceapi.h>
#include <mmreg.h>

#include <wil/com.h>

#include <atomic>
#include <memory>
#include <new>
#include <utility>

#include "common/error.hpp"
#include "protocol/constants.hpp"

namespace viewport::audio {

namespace {

constexpr WORD k_bits_per_sample = 32;
constexpr WORD k_block_align = protocol::k_audio_channels * (k_bits_per_sample / 8);

} // namespace

WAVEFORMATEXTENSIBLE stream_format() noexcept {
    WAVEFORMATEXTENSIBLE format{};
    format.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
    format.Format.nChannels = protocol::k_audio_channels;
    format.Format.nSamplesPerSec = protocol::k_audio_sample_rate;
    format.Format.wBitsPerSample = k_bits_per_sample;
    format.Format.nBlockAlign = k_block_align;
    format.Format.nAvgBytesPerSec = protocol::k_audio_sample_rate * k_block_align;
    format.Format.cbSize = sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX);
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-union-access): WASAPI's format structure.
    format.Samples.wValidBitsPerSample = k_bits_per_sample;
    format.dwChannelMask = SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT;
    format.SubFormat = KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;
    return format;
}

bool is_stream_format(const WAVEFORMATEX& format) noexcept {
    const bool layout = format.nChannels == protocol::k_audio_channels
                        && format.nSamplesPerSec == protocol::k_audio_sample_rate
                        && format.wBitsPerSample == k_bits_per_sample;
    if (!layout) {
        return false;
    }
    if (format.wFormatTag == WAVE_FORMAT_IEEE_FLOAT) {
        return true;
    }
    if (format.wFormatTag != WAVE_FORMAT_EXTENSIBLE
        || format.cbSize < sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX)) {
        return false;
    }
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): WASAPI's extensible format.
    const auto& extensible = reinterpret_cast<const WAVEFORMATEXTENSIBLE&>(format);
    return extensible.SubFormat == KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;
}

Result<wil::com_ptr_nothrow<IMMDevice>> default_render_device() {
    wil::com_ptr_nothrow<IMMDeviceEnumerator> enumerator;
    HRESULT result = CoCreateInstance(
        __uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&enumerator)
    );
    if (FAILED(result)) {
        return std::unexpected{hresult_error("creating the audio device list", result)};
    }
    wil::com_ptr_nothrow<IMMDevice> device;
    result = enumerator->GetDefaultAudioEndpoint(eRender, eConsole, device.put());
    if (FAILED(result)) {
        return std::unexpected{hresult_error("finding the default audio output", result)};
    }
    return device;
}

Result<wil::com_ptr_nothrow<IAudioClient>> activate_client(IMMDevice& device) {
    wil::com_ptr_nothrow<IAudioClient> client;
    const HRESULT result =
        device.Activate(__uuidof(IAudioClient), CLSCTX_INPROC_SERVER, nullptr, client.put_void());
    if (FAILED(result)) {
        return std::unexpected{hresult_error("opening the audio device", result)};
    }
    return client;
}

/// Windows' callback object. Reference counted like any COM object; only the default-device
/// change matters.
class DefaultDeviceWatcher::Client final : public IMMNotificationClient {
public:
    [[nodiscard]] bool take_change() noexcept {
        return m_changed.exchange(false, std::memory_order_acq_rel);
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** object) override {
        if (object == nullptr) {
            return E_POINTER;
        }
        if (id == __uuidof(IUnknown) || id == __uuidof(IMMNotificationClient)) {
            *object = static_cast<IMMNotificationClient*>(this);
            AddRef();
            return S_OK;
        }
        *object = nullptr;
        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override {
        return m_references.fetch_add(1, std::memory_order_relaxed) + 1;
    }

    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG remaining = m_references.fetch_sub(1, std::memory_order_acq_rel) - 1;
        if (remaining == 0) {
            delete this; // NOLINT(cppcoreguidelines-owning-memory): COM lifetime.
        }
        return remaining;
    }

    HRESULT STDMETHODCALLTYPE
    OnDefaultDeviceChanged(EDataFlow flow, ERole role, LPCWSTR /*device_id*/) override {
        if (flow == eRender && role == eConsole) {
            m_changed.store(true, std::memory_order_release);
        }
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR /*device_id*/) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR /*device_id*/) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE
    OnDeviceStateChanged(LPCWSTR /*device_id*/, DWORD /*state*/) override {
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE
    OnPropertyValueChanged(LPCWSTR /*device_id*/, const PROPERTYKEY /*key*/) override {
        return S_OK;
    }

    /// Public for the type checks; only Release() destroys a Client.
    virtual ~Client() = default;

    Client() = default;
    Client(const Client&) = delete;
    Client& operator=(const Client&) = delete;
    Client(Client&&) = delete;
    Client& operator=(Client&&) = delete;

private:
    std::atomic<ULONG> m_references{1};
    std::atomic<bool> m_changed{false};
};

Result<std::unique_ptr<DefaultDeviceWatcher>> DefaultDeviceWatcher::start() {
    wil::com_ptr_nothrow<IMMDeviceEnumerator> enumerator;
    HRESULT result = CoCreateInstance(
        __uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&enumerator)
    );
    if (FAILED(result)) {
        return std::unexpected{hresult_error("creating the audio device list", result)};
    }
    wil::com_ptr_nothrow<Client> client;
    client.attach(new (std::nothrow) Client{}); // NOLINT(cppcoreguidelines-owning-memory)
    if (!client) {
        return make_unexpected(ErrorKind::Internal, "out of memory");
    }
    result = enumerator->RegisterEndpointNotificationCallback(client.get());
    if (FAILED(result)) {
        return std::unexpected{hresult_error("watching the audio devices", result)};
    }
    return std::unique_ptr<DefaultDeviceWatcher>{
        new DefaultDeviceWatcher{std::move(enumerator), std::move(client)}
    };
}

DefaultDeviceWatcher::DefaultDeviceWatcher(
    wil::com_ptr_nothrow<IMMDeviceEnumerator> enumerator, wil::com_ptr_nothrow<Client> client
) noexcept
    : m_enumerator{std::move(enumerator)}, m_client{std::move(client)} {}

DefaultDeviceWatcher::~DefaultDeviceWatcher() {
    // After this returns Windows makes no further calls into the client.
    m_enumerator->UnregisterEndpointNotificationCallback(m_client.get());
}

bool DefaultDeviceWatcher::take_change() noexcept {
    return m_client->take_change();
}

} // namespace viewport::audio

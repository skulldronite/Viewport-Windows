#include "host/video/desktop_duplicator.hpp"

#include <windows.h>

#include <d3d11.h>
#include <dxgi1_6.h>

#include <wil/com.h>

#include <array>
#include <chrono>
#include <cstdint>
#include <utility>

#include "common/error.hpp"
#include "common/log.hpp"
#include "host/video/gpu_device.hpp"
#include "host/video/pointer_shape.hpp"

namespace viewport::host {

namespace {

/// Microseconds from a QueryPerformanceCounter value until now (0 if it lies in the future).
[[nodiscard]] std::uint64_t microseconds_since(LARGE_INTEGER then) noexcept {
    LARGE_INTEGER now{};
    LARGE_INTEGER frequency{};
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&frequency);
    if (frequency.QuadPart <= 0 || now.QuadPart <= then.QuadPart) {
        return 0;
    }
    constexpr LONGLONG k_per_second = 1'000'000;
    return static_cast<std::uint64_t>(
        (now.QuadPart - then.QuadPart) * k_per_second / frequency.QuadPart
    );
}

[[nodiscard]] Result<wil::com_ptr_nothrow<IDXGIOutputDuplication>> duplicate(const GpuDevice& gpu) {
    wil::com_ptr_nothrow<IDXGIOutputDuplication> duplication;
    // DuplicateOutput1 lets us insist on 8-bit BGRA; fall back to the DXGI 1.2 call otherwise.
    if (const auto output5 = gpu.output.try_query<IDXGIOutput5>()) {
        constexpr std::array k_formats{DXGI_FORMAT_B8G8R8A8_UNORM};
        const HRESULT result = output5->DuplicateOutput1(
            gpu.device.get(),
            0,
            static_cast<UINT>(k_formats.size()),
            k_formats.data(),
            duplication.put()
        );
        if (SUCCEEDED(result)) {
            return duplication;
        }
        log::warning(
            "DuplicateOutput1 failed ({:#010x}); trying DuplicateOutput",
            static_cast<unsigned>(result)
        );
    }
    const HRESULT result = gpu.output->DuplicateOutput(gpu.device.get(), duplication.put());
    if (FAILED(result)) {
        if (result == E_ACCESSDENIED) {
            return make_unexpected(ErrorKind::Closed, "The desktop cannot be captured right now.");
        }
        return std::unexpected{hresult_error("Starting desktop capture", result)};
    }
    return duplication;
}

} // namespace

Result<DesktopDuplicator> DesktopDuplicator::create(const GpuDevice& gpu) {
    auto duplication = duplicate(gpu);
    if (!duplication) {
        return std::unexpected{std::move(duplication.error())};
    }
    DXGI_OUTDUPL_DESC description{};
    (*duplication)->GetDesc(&description);
    if (description.Rotation != DXGI_MODE_ROTATION_IDENTITY
        && description.Rotation != DXGI_MODE_ROTATION_UNSPECIFIED) {
        log::warning("the captured monitor is rotated; the stream will appear rotated");
    }

    D3D11_TEXTURE2D_DESC texture{};
    texture.Width = description.ModeDesc.Width;
    texture.Height = description.ModeDesc.Height;
    texture.MipLevels = 1;
    texture.ArraySize = 1;
    texture.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    texture.SampleDesc.Count = 1;
    texture.Usage = D3D11_USAGE_DEFAULT;
    texture.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    DesktopDuplicator duplicator;
    if (const HRESULT result =
            gpu.device->CreateTexture2D(&texture, nullptr, duplicator.m_image.put());
        FAILED(result)) {
        return std::unexpected{hresult_error("Creating the capture texture", result)};
    }
    duplicator.m_context = gpu.context;
    duplicator.m_duplication = std::move(*duplication);
    duplicator.m_size = SourceSize{
        .width = static_cast<std::uint16_t>(texture.Width),
        .height = static_cast<std::uint16_t>(texture.Height),
    };
    log::info("capturing {}x{}", texture.Width, texture.Height);
    return duplicator;
}

Result<bool> DesktopDuplicator::acquire(std::chrono::milliseconds timeout) {
    DXGI_OUTDUPL_FRAME_INFO info{};
    wil::com_ptr_nothrow<IDXGIResource> resource;
    const auto wait =
        static_cast<UINT>(std::max<std::chrono::milliseconds::rep>(timeout.count(), 0));
    const HRESULT result = m_duplication->AcquireNextFrame(wait, &info, resource.put());
    if (result == DXGI_ERROR_WAIT_TIMEOUT) {
        return false;
    }
    if (result == DXGI_ERROR_ACCESS_LOST || result == DXGI_ERROR_INVALID_CALL) {
        return make_unexpected(ErrorKind::Closed, "Desktop capture was interrupted.");
    }
    if (FAILED(result)) {
        return std::unexpected{hresult_error("AcquireNextFrame", result)};
    }

    collect_pointer(info);

    // LastPresentTime is zero when only the mouse pointer changed: no new image to copy.
    const bool image_changed = info.LastPresentTime.QuadPart != 0;
    if (image_changed) {
        m_image_age_us = microseconds_since(info.LastPresentTime);
        if (const auto texture = resource.try_query<ID3D11Texture2D>()) {
            m_context->CopyResource(m_image.get(), texture.get());
        }
    }
    m_duplication->ReleaseFrame();
    return image_changed;
}

void DesktopDuplicator::collect_pointer(const DXGI_OUTDUPL_FRAME_INFO& info) {
    // LastMouseUpdateTime is zero when the frame says nothing about the pointer.
    if (info.LastMouseUpdateTime.QuadPart != 0) {
        const bool visible = info.PointerPosition.Visible != FALSE;
        if (m_pointer_visible != visible) {
            m_pointer_visible = visible;
            m_pointer.visible = visible;
        }
    }
    if (info.PointerShapeBufferSize == 0) {
        return; // the shape did not change
    }
    m_pointer_buffer.resize(info.PointerShapeBufferSize);
    UINT required = 0;
    DXGI_OUTDUPL_POINTER_SHAPE_INFO shape{};
    const HRESULT result = m_duplication->GetFramePointerShape(
        static_cast<UINT>(m_pointer_buffer.size()), m_pointer_buffer.data(), &required, &shape
    );
    if (FAILED(result)) {
        log::debug(
            "pointer shape unavailable: {}",
            hresult_error("GetFramePointerShape", result).describe()
        );
        return;
    }
    if (auto converted = to_cursor_shape(shape, m_pointer_buffer)) {
        m_pointer.shape = std::move(*converted);
    } else {
        log::debug("pointer shape of type {} ignored", shape.Type);
    }
}

} // namespace viewport::host

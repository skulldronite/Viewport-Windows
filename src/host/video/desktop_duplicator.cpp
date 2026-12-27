#include "host/video/desktop_duplicator.hpp"

#include <windows.h>

#include <d3d11.h>
#include <dxgi1_6.h>
#include <shellscalingapi.h>

#include <wil/com.h>

#include <array>
#include <chrono>
#include <cstdint>
#include <format>
#include <utility>

#include "common/error.hpp"
#include "common/log.hpp"
#include "host/video/gpu_device.hpp"
#include "host/video/pointer_shape.hpp"
#include "host/video/rotation.hpp"

namespace viewport::host {

namespace {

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
    DXGI_OUTPUT_DESC output{};
    if (const HRESULT result = gpu.output->GetDesc(&output); FAILED(result)) {
        return std::unexpected{hresult_error("Reading the monitor's layout", result)};
    }
    // The desktop as Windows lays it out; the image arrives in the panel's own orientation.
    const SourceSize desktop{
        .width = static_cast<std::uint16_t>(
            output.DesktopCoordinates.right - output.DesktopCoordinates.left
        ),
        .height = static_cast<std::uint16_t>(
            output.DesktopCoordinates.bottom - output.DesktopCoordinates.top
        ),
    };
    const Rotation rotation = rotation_of(description.Rotation);
    const SourceSize image = image_size(desktop, rotation);

    D3D11_TEXTURE2D_DESC texture{};
    texture.Width = image.width;
    texture.Height = image.height;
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
    duplicator.m_size = image;
    duplicator.m_rotation = rotation;
    // The scaling Windows draws this monitor's pointer for (this process is per-monitor aware,
    // so the real value is reported).
    UINT dpi_x = protocol::k_standard_dpi;
    UINT dpi_y = protocol::k_standard_dpi;
    if (SUCCEEDED(GetDpiForMonitor(output.Monitor, MDT_EFFECTIVE_DPI, &dpi_x, &dpi_y))) {
        duplicator.m_dpi = dpi_x;
    }
    if (rotation == Rotation::None) {
        log::info("capturing {}x{}", desktop.width, desktop.height);
    } else {
        log::info(
            "capturing {}x{} (the panel is turned {} degrees: {}x{} images)",
            desktop.width,
            desktop.height,
            degrees(rotation),
            image.width,
            image.height
        );
    }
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
    Status copied;
    if (image_changed) {
        m_presented_frames = info.AccumulatedFrames;
        copied = copy_image(resource.get());
    }
    m_duplication->ReleaseFrame();
    if (!copied) {
        return std::unexpected{std::move(copied.error())};
    }
    return image_changed;
}

Status DesktopDuplicator::copy_image(IDXGIResource* resource) {
    const auto texture = wil::try_com_query_nothrow<ID3D11Texture2D>(resource);
    if (!texture) {
        return make_unexpected(ErrorKind::Internal, "the desktop image is not a texture");
    }
    // CopyResource silently does nothing between textures of different sizes, which would
    // leave the stream black: start again with the size Windows now delivers.
    D3D11_TEXTURE2D_DESC delivered{};
    texture->GetDesc(&delivered);
    if (delivered.Width != m_size.width || delivered.Height != m_size.height) {
        return make_unexpected(
            ErrorKind::Closed,
            std::format(
                "the desktop image is {}x{}, expected {}x{}",
                delivered.Width,
                delivered.Height,
                m_size.width,
                m_size.height
            )
        );
    }
    m_context->CopyResource(m_image.get(), texture.get());
    return {};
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
    if (auto converted = to_cursor_shape(shape, m_pointer_buffer, m_dpi)) {
        m_pointer.shape = std::move(*converted);
    } else {
        log::debug("pointer shape of type {} ignored", shape.Type);
    }
}

} // namespace viewport::host

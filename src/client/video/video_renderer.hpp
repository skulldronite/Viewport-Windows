// Shows decoded pictures in a window with the lowest presentation latency D3D11 allows.
//
// Flip-model swap chain with a maximum frame latency of one: drawing waits on DXGI's waitable
// object, so a frame never queues behind the display. The picture is letterboxed to keep its
// aspect ratio. In low-latency mode (where the display supports tearing) frames are presented
// immediately instead of at the next refresh. DXGI's own Alt+Enter handling is disabled; the
// window decides about full screen.
//
// For diagnostics it remembers when each recent frame was presented and, from DXGI's frame
// statistics, reports when a frame actually reached the screen.

#pragma once

#include <windows.h>

#include <d3d11.h>
#include <dxgi1_6.h>

#include <wil/com.h>
#include <wil/resource.h>

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <utility>

#include "client/video/video_decoder.hpp"
#include "client/video/video_device.hpp"
#include "common/error.hpp"

namespace viewport::client {

/// What DXGI's frame statistics said after a Present.
struct DisplayTiming {
    bool available = false; ///< False: the driver or compositor gave no statistics.
    /// Present call to the refresh that showed it, for a frame newly reported as shown.
    std::optional<std::uint64_t> present_to_screen_us;
};

class VideoRenderer {
public:
    [[nodiscard]] static Result<std::unique_ptr<VideoRenderer>>
    create(const VideoDevice& device, HWND window);

    VideoRenderer(const VideoRenderer&) = delete;
    VideoRenderer& operator=(const VideoRenderer&) = delete;
    VideoRenderer(VideoRenderer&&) = delete;
    VideoRenderer& operator=(VideoRenderer&&) = delete;
    ~VideoRenderer() = default;

    /// Waits (up to `timeout`) until the swap chain can take a frame without queueing.
    [[nodiscard]] bool wait_until_ready(std::chrono::milliseconds timeout) const noexcept;

    /// Draws `picture` letterboxed and presents it.
    [[nodiscard]] Status present(const DecodedPicture& picture);

    /// Matches the swap chain to a new window size (physical pixels).
    [[nodiscard]] Status resize(UINT width, UINT height);

    /// Present without waiting for the display refresh (may tear). Ignored if unsupported.
    void set_low_latency(bool enabled) noexcept { m_low_latency = enabled && m_tearing_supported; }

    /// Asks DXGI which frame was last shown and when (call after present()).
    [[nodiscard]] DisplayTiming poll_display_timing();

    [[nodiscard]] bool tearing_supported() const noexcept { return m_tearing_supported; }

private:
    VideoRenderer() = default;

    [[nodiscard]] Status create_swap_chain(const VideoDevice& device, HWND window);
    [[nodiscard]] Status create_pipeline_state();
    [[nodiscard]] Status create_back_buffer_view();
    [[nodiscard]] Status bind_picture(const DecodedPicture& picture);
    void set_picture_area(const DecodedPicture& picture, UINT texture_width, UINT texture_height);

    wil::com_ptr_nothrow<ID3D11Device> m_device;
    wil::com_ptr_nothrow<ID3D11DeviceContext> m_context;
    wil::com_ptr_nothrow<IDXGISwapChain2> m_swap_chain;
    wil::unique_handle m_frame_ready; ///< DXGI frame-latency waitable object.
    wil::com_ptr_nothrow<ID3D11RenderTargetView> m_back_buffer;
    wil::com_ptr_nothrow<ID3D11VertexShader> m_vertex_shader;
    wil::com_ptr_nothrow<ID3D11PixelShader> m_pixel_shader;
    wil::com_ptr_nothrow<ID3D11SamplerState> m_sampler;
    wil::com_ptr_nothrow<ID3D11Buffer> m_area_constants;

    /// The pixel shader's PictureArea constants: which part of the texture is the picture.
    struct PictureArea {
        std::array<float, 2> uv_scale{};
        std::array<float, 2> luma_limit{};
        std::array<float, 2> chroma_limit{};
        std::array<float, 2> unused{};

        bool operator==(const PictureArea&) const = default;
    };
    PictureArea m_area; ///< As last uploaded.

    /// Plane views per decoder texture slice (the decoder reuses a small pool).
    struct PlaneViews {
        wil::com_ptr_nothrow<ID3D11ShaderResourceView> luma;
        wil::com_ptr_nothrow<ID3D11ShaderResourceView> chroma;
        UINT texture_width = 0;
        UINT texture_height = 0;
    };
    std::map<std::pair<ID3D11Texture2D*, UINT>, PlaneViews> m_views;

    /// Recent presents: DXGI's present count and when it was made (QPC microseconds).
    struct PresentRecord {
        UINT count = 0;
        std::uint64_t at_us = 0;
    };
    static constexpr std::size_t k_present_history = 8;
    std::array<PresentRecord, k_present_history> m_presents{};
    std::size_t m_next_present = 0;
    UINT m_last_shown_count = 0;

    UINT m_width = 0;
    UINT m_height = 0;
    UINT m_swap_flags = 0;
    bool m_tearing_supported = false;
    bool m_low_latency = false;
};

} // namespace viewport::client

// Shows decoded pictures in a window with the lowest presentation latency D3D11 allows.
//
// Flip-model swap chain with a maximum frame latency of one: drawing waits on DXGI's waitable
// object, so a frame never queues behind the display. The picture is letterboxed to keep its
// aspect ratio. In low-latency mode (where the display supports tearing) frames are presented
// immediately instead of at the next refresh. DXGI's own Alt+Enter handling is disabled; the
// window decides about full screen.
//
// Each decoded picture is first copied (GPU to GPU) out of the decoder's texture array into the
// renderer's own NV12 texture, and drawn from there. Direct3D 11 does not allow sampling a
// decoder's output surfaces directly; most drivers tolerate it, but an old Intel driver (HD 4000)
// then drew pictures the decoder had not finished writing, so changed areas showed an older
// frame until the next one arrived. A copy is the supported path and costs ~1 MB-3 MB of GPU
// bandwidth per frame.

#pragma once

#include <windows.h>

#include <d3d11.h>
#include <dxgi1_6.h>

#include <wil/com.h>
#include <wil/resource.h>

#include <array>
#include <chrono>
#include <cstdint>
#include <memory>

#include "client/video/plane_uploader.hpp"
#include "client/video/video_decoder.hpp"
#include "client/video/video_device.hpp"
#include "common/error.hpp"

namespace viewport::client {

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

    /// false: never draw the picture bigger than it is (see letterbox.hpp).
    void set_enlarge(bool enabled) noexcept { m_enlarge = enabled; }

    /// Not 0: decoded frames are in full colour (protocol/full_colour.hpp) and show a picture
    /// this tall.
    void set_full_colour(std::uint16_t picture_height) noexcept {
        m_full_colour_height = picture_height;
    }

private:
    VideoRenderer() = default;

    [[nodiscard]] Status create_swap_chain(const VideoDevice& device, HWND window);
    [[nodiscard]] Status create_pipeline_state();
    [[nodiscard]] Status create_back_buffer_view();
    /// (Re)creates the picture copy for decoder textures of this size.
    [[nodiscard]] Status prepare_copy(UINT width, UINT height);
    [[nodiscard]] Status bind_picture(const DecodedPicture& picture);
    /// Draws the bound picture (`picture_width` x `picture_height`) letterboxed and presents it.
    [[nodiscard]] Status draw_and_present(int picture_width, int picture_height);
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
        float colour_top = 0.0F; ///< Full colour: the second block's first row. Else 0.
        float unused = 0.0F;

        bool operator==(const PictureArea&) const = default;
    };
    PictureArea m_area; ///< As last uploaded.

    /// The renderer's own copy of the current picture, the same size as the decoder's textures.
    struct PictureCopy {
        wil::com_ptr_nothrow<ID3D11Texture2D> texture;
        wil::com_ptr_nothrow<ID3D11ShaderResourceView> luma;
        wil::com_ptr_nothrow<ID3D11ShaderResourceView> chroma;
        UINT width = 0;
        UINT height = 0;
    };
    PictureCopy m_copy;
    PlaneUploader m_upload; ///< For CPU-decoded pictures.

    UINT m_width = 0;
    UINT m_height = 0;
    UINT m_swap_flags = 0;
    bool m_tearing_supported = false;
    bool m_low_latency = false;
    bool m_enlarge = true;
    std::uint16_t m_full_colour_height = 0;

    /// The height of the picture shown: less than the decoded one in full colour.
    [[nodiscard]] int shown_height(const DecodedPicture& picture) const noexcept;
};

} // namespace viewport::client

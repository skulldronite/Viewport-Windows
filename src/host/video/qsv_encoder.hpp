// Intel's hardware encoder (Quick Sync) through the oneVPL dispatcher, with the settings shared
// by every encoder (see video_encoder.hpp). The dispatcher loads whichever runtime Intel's
// display driver installed: oneVPL on newer chips, the older Media SDK on HD 4000 to HD 620.
//
// The NV12 picture is handed over in system memory: each frame is copied from the texture
// given at creation to the processor (on an integrated GPU that memory is shared, so this costs
// about 1-2 ms). That avoids a Direct3D frame allocator, the part of Quick Sync that differs
// most between chip generations. The oneVPL headers stay inside qsv_encoder.cpp.

#pragma once

#include <d3d11.h>

#include <memory>
#include <string_view>

#include "common/error.hpp"
#include "host/broker/stream_config.hpp"
#include "host/video/gpu_device.hpp"
#include "host/video/video_encoder.hpp"

namespace viewport::host {

class QsvEncoder final : public VideoEncoder {
public:
    /// The codecs Quick Sync offers (none without Intel's runtime), with the runtime's version
    /// and the reasons for any refusal.
    [[nodiscard]] static EncoderProbe probe();

    /// `input` must be an NV12 texture on `gpu`'s device of the settings' size.
    [[nodiscard]] static Result<std::unique_ptr<QsvEncoder>>
    create(const GpuDevice& gpu, const EncoderSettings& settings, ID3D11Texture2D& input);

    QsvEncoder(const QsvEncoder&) = delete;
    QsvEncoder& operator=(const QsvEncoder&) = delete;
    QsvEncoder(QsvEncoder&&) = delete;
    QsvEncoder& operator=(QsvEncoder&&) = delete;
    ~QsvEncoder() override;

    [[nodiscard]] Result<EncodedFrame> encode(bool keyframe) override;
    [[nodiscard]] const EncoderSettings& settings() const noexcept override { return m_settings; }
    [[nodiscard]] std::string_view name() const noexcept override { return "Quick Sync"; }

private:
    struct State; ///< oneVPL session, surface and bitstream buffers.

    QsvEncoder(const EncoderSettings& settings, std::unique_ptr<State> state) noexcept;

    /// Copies the input texture into the encoder's input surface.
    [[nodiscard]] Status upload();

    EncoderSettings m_settings;
    std::unique_ptr<State> m_state;
};

} // namespace viewport::host

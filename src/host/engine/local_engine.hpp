// The engine that works inside this process: Desktop Duplication and the hardware encoder
// (VideoStreamer), loopback recording (AudioStreamer) and SendInput (InputInjector).

#pragma once

#include <memory>
#include <mutex>
#include <span>

#include "host/audio/audio_streamer.hpp"
#include "host/engine/host_engine.hpp"
#include "host/input/input_injector.hpp"
#include "host/video/video_streamer.hpp"

namespace viewport::host {

class LocalEngine final : public HostEngine {
public:
    LocalEngine() = default;
    LocalEngine(const LocalEngine&) = delete;
    LocalEngine& operator=(const LocalEngine&) = delete;
    LocalEngine(LocalEngine&&) = delete;
    LocalEngine& operator=(LocalEngine&&) = delete;
    ~LocalEngine() override;

    void connect_outputs(EngineOutputs outputs) override;
    [[nodiscard]] Result<protocol::StreamStarted>
    start_video(const protocol::StreamRequest& request, SourceSize source) override;
    void stop_video() override;
    void request_keyframe() noexcept override;
    [[nodiscard]] Status start_audio() override;
    void stop_audio() override;
    void apply_input(std::span<const protocol::InputEvent> events) override;
    void release_input() override;

private:
    EngineOutputs m_outputs; ///< Set before anything starts, then only read.
    InputInjector m_injector;

    std::mutex m_video_mutex; ///< Guards m_video itself (not its work).
    std::unique_ptr<VideoStreamer> m_video;

    std::mutex m_audio_mutex; ///< Guards m_audio itself (not its work).
    std::unique_ptr<AudioStreamer> m_audio;
};

} // namespace viewport::host

#include "host/engine/local_engine.hpp"

#include <memory>
#include <mutex>
#include <span>
#include <utility>

#include "common/error.hpp"

namespace viewport::host {

LocalEngine::~LocalEngine() {
    stop_video();
    stop_audio();
}

void LocalEngine::connect_outputs(EngineOutputs outputs) {
    m_outputs = std::move(outputs);
}

Result<protocol::StreamStarted>
LocalEngine::start_video(const protocol::StreamRequest& request, SourceSize source) {
    stop_video();
    auto video = VideoStreamer::start(request, source, m_outputs.frame, m_outputs.pointer);
    if (!video) {
        return std::unexpected{std::move(video.error())};
    }
    protocol::StreamStarted stream = (*video)->stream();
    const std::scoped_lock lock{m_video_mutex};
    m_video = std::move(*video);
    return stream;
}

void LocalEngine::stop_video() {
    std::unique_ptr<VideoStreamer> stopping;
    {
        const std::scoped_lock lock{m_video_mutex};
        stopping = std::move(m_video);
    }
    // Destroyed (and joined) with no lock held: its sink may be waiting for one of ours.
    stopping.reset();
}

void LocalEngine::request_keyframe() noexcept {
    const std::scoped_lock lock{m_video_mutex};
    if (m_video) {
        m_video->request_keyframe();
    }
}

Status LocalEngine::start_audio() {
    const std::scoped_lock lock{m_audio_mutex};
    if (m_audio) {
        return {};
    }
    auto audio = AudioStreamer::start(m_outputs.audio);
    if (!audio) {
        return std::unexpected{std::move(audio.error())};
    }
    m_audio = std::move(*audio);
    return {};
}

void LocalEngine::stop_audio() {
    std::unique_ptr<AudioStreamer> stopping;
    {
        const std::scoped_lock lock{m_audio_mutex};
        stopping = std::move(m_audio);
    }
    stopping.reset(); // joined with no lock held, as in stop_video()
}

void LocalEngine::apply_input(std::span<const protocol::InputEvent> events) {
    m_injector.apply(events);
}

void LocalEngine::release_input() {
    m_injector.release_all();
}

} // namespace viewport::host

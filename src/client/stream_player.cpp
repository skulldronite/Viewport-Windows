#include "client/stream_player.hpp"

#include <windows.h>

#include <format>
#include <functional>
#include <memory>
#include <span>
#include <utility>

#include "client/stats_reporter.hpp"
#include "client/ui/stream_window.hpp"
#include "client/video/decoder_choice.hpp"
#include "client/video/media_receiver.hpp"
#include "client/video/stream_statistics.hpp"
#include "client/video/video_device.hpp"
#include "client/video/video_pipeline.hpp"
#include "common/clock.hpp"
#include "common/error.hpp"
#include "common/log.hpp"
#include "net/endpoint.hpp"
#include "protocol/control_messages.hpp"
#include "protocol/input_events.hpp"
#include "protocol/video_framing.hpp"
#include "session/client_session.hpp"

namespace viewport::client {

namespace {

/// Logs where the stream is decoded, and why.
void log_decoder(const VideoDevice& device) {
    if (device.decoder.kind == DecoderKind::Hardware) {
        log::info("decoding on the GPU ({})", device.adapter_name);
        return;
    }
    log::info(
        "decoding on the processor: {} is on the list ({})",
        device.adapter_name,
        device.decoder.reason
    );
}

} // namespace

Result<std::unique_ptr<StreamPlayer>> StreamPlayer::start(
    const VideoDevice& device,
    const session::ClientSession& session,
    session::ClientSession::DatagramKeys keys,
    const protocol::StreamStarted& stream,
    std::function<void()> close_requested
) {
    // Private constructor, so std::make_unique cannot be used.
    std::unique_ptr<StreamPlayer> player{new StreamPlayer{}};
    player->m_statistics = std::make_unique<StreamStatistics>(monotonic_microseconds());
    StreamStatistics* const statistics = player->m_statistics.get();

    const auto title = std::format("{} - Viewport", net::to_string(session.host().address));
    auto window = StreamWindow::create(title, stream.width, stream.height);
    if (!window) {
        return std::unexpected{std::move(window.error())};
    }
    player->m_window = std::move(*window);

    auto pipeline = VideoPipeline::start(
        device,
        player->m_window->handle(),
        stream.codec,
        [&session] {
            if (auto sent = session.send(protocol::KeyframeRequest{}); !sent) {
                log::warning("keyframe request not sent: {}", sent.error().describe());
            }
        },
        statistics
    );
    if (!pipeline) {
        return std::unexpected{std::move(pipeline.error())};
    }
    player->m_pipeline = std::move(*pipeline);

    VideoPipeline* const video = player->m_pipeline.get();
    auto receiver = MediaReceiver::start(
        session.host(),
        std::move(keys.send),
        std::move(keys.receive),
        [video](protocol::AssembledFrame frame) { video->submit(std::move(frame)); },
        statistics
    );
    if (!receiver) {
        return std::unexpected{std::move(receiver.error())};
    }
    player->m_receiver = std::move(*receiver);

    // Window events run on this (the window's) thread; the destructor clears them before the
    // receiver and the pipeline go, so both pointers are valid whenever they run.
    MediaReceiver* const media = player->m_receiver.get();
    player->m_window->set_events(
        StreamWindow::Events{
            .close_requested = std::move(close_requested),
            .resized = [video](UINT width, UINT height) { video->resize(width, height); },
            .input = [media](
                         std::span<const protocol::InputEvent> events
                     ) { media->send_input(events); },
        }
    );

    player->m_reporter = StatsReporter::start(*statistics, session);
    log_decoder(device);
    player->m_window->show();
    log::info(
        "playing {} x {} at {} fps",
        stream.width,
        stream.height,
        static_cast<int>(stream.frame_rate)
    );
    return player;
}

StreamPlayer::~StreamPlayer() {
    if (m_window) {
        m_window->set_events({});
    }
}

} // namespace viewport::client

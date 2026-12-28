#include "client/stream_player.hpp"

#include <windows.h>

#include <chrono>
#include <format>
#include <functional>
#include <memory>
#include <mutex>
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

[[nodiscard]] bool
same_format(const protocol::StreamStarted& a, const protocol::StreamStarted& b) noexcept {
    return a.codec == b.codec && a.width == b.width && a.height == b.height
           && a.full_colour == b.full_colour;
}

} // namespace

Result<std::unique_ptr<StreamPlayer>> StreamPlayer::start(
    const VideoDevice& device,
    const net::Endpoint& host,
    const protocol::StreamStarted& stream,
    std::function<void()> close_requested,
    decltype(StreamWindow::Events::dropped) dropped
) {
    // Private constructor, so std::make_unique cannot be used.
    std::unique_ptr<StreamPlayer> player{new StreamPlayer{device}};
    player->m_statistics = std::make_unique<StreamStatistics>(monotonic_microseconds());

    const auto title = std::format("{} - Viewport", net::to_string(host.address));
    auto window = StreamWindow::create(title, stream.width, stream.height);
    if (!window) {
        return std::unexpected{std::move(window.error())};
    }
    player->m_window = std::move(*window);
    if (auto started = player->start_pipeline(stream); !started) {
        return std::unexpected{std::move(started.error())};
    }

    // Window events run on this (the window's) thread, like attach() and detach(), so the
    // receiver they reach is always the current one. The destructor clears them first.
    const StreamPlayer* const self = player.get();
    player->m_window->set_events(
        StreamWindow::Events{
            .close_requested = std::move(close_requested),
            .resized = [self](UINT width, UINT height) { self->m_pipeline->resize(width, height); },
            .input =
                [self](std::span<const protocol::InputEvent> events) {
                    if (self->m_receiver) {
                        self->m_receiver->send_input(events);
                    }
                },
            .secure_attention =
                [target = player.get()] {
                    target->send(protocol::SecureAttention{}, "Ctrl+Alt+Del");
                },
            .lock = [target = player.get()] { target->send(protocol::LockWorkstation{}, "Lock"); },
            .dropped = std::move(dropped),
        }
    );
    log_decoder(device);
    player->m_window->show();
    return player;
}

StreamPlayer::~StreamPlayer() {
    if (m_window) {
        m_window->set_events({});
    }
    detach();
}

Status StreamPlayer::start_pipeline(const protocol::StreamStarted& stream) {
    m_pipeline.reset(); // one swap chain per window: the old one goes first
    StreamPlayer* const self = this;
    auto pipeline = VideoPipeline::start(
        *m_device,
        m_window->handle(),
        stream.codec,
        [self] { self->request_keyframe(); },
        m_statistics.get(),
        stream.full_colour ? stream.height : std::uint16_t{0}
    );
    if (!pipeline) {
        return std::unexpected{std::move(pipeline.error())};
    }
    m_pipeline = std::move(*pipeline);
    m_pipeline->set_enlarge(m_enlarge);
    m_window->set_stream_size(stream.width, stream.height);
    m_stream = stream;
    return {};
}

Status StreamPlayer::attach(
    const session::ClientSession& session,
    session::ClientSession::DatagramKeys keys,
    const protocol::StreamStarted& stream
) {
    detach();
    if (!same_format(stream, m_stream)) {
        if (auto started = start_pipeline(stream); !started) {
            return started;
        }
    } else {
        m_pipeline->restart_stream();
    }

    configure_audio(stream);

    VideoPipeline* const video = m_pipeline.get();
    AudioHandler on_audio;
    if (AudioPlayer* const sound = m_audio.get(); sound != nullptr) {
        on_audio = [sound](const protocol::AudioPacket& packet) {
            sound->push(packet);
        };
    }
    auto receiver = MediaReceiver::start(
        session.host(),
        std::move(keys.send),
        std::move(keys.receive),
        [video](protocol::AssembledFrame frame) { video->submit(std::move(frame)); },
        m_statistics.get(),
        std::move(on_audio)
    );
    if (!receiver) {
        return std::unexpected{std::move(receiver.error())};
    }
    {
        const std::scoped_lock lock{m_session_mutex};
        m_session = &session;
    }
    m_receiver = std::move(*receiver);
    m_reporter = StatsReporter::start(*m_statistics, session);
    m_window->hide_reconnecting();
    if (!stream.video_problem.empty()) {
        log::error("the host could not start video: {}", stream.video_problem);
        m_window->show_message("Video could not start: " + stream.video_problem);
    }
    log::info(
        "playing {} x {} at {} fps, {}",
        stream.width,
        stream.height,
        static_cast<int>(stream.frame_rate),
        m_audio ? "with sound" : "without sound"
    );
    return {};
}

void StreamPlayer::configure_audio(const protocol::StreamStarted& stream) {
    if (!stream.audio) {
        m_audio.reset();
    } else if (!m_audio) {
        if (auto player = AudioPlayer::start(); player) {
            m_audio = std::move(*player);
        } else {
            log::error("sound cannot play: {}", player.error().describe());
        }
    }
    m_window->set_local_volume_keys(m_audio != nullptr);
}

void StreamPlayer::detach() {
    m_reporter.reset();
    m_receiver.reset();
    {
        const std::scoped_lock lock{m_session_mutex};
        m_session = nullptr;
    }
    if (m_window) {
        m_window->release_input();
    }
}

void StreamPlayer::set_enlarge(bool enabled) {
    m_enlarge = enabled;
    m_window->set_enlarge(enabled);
    if (m_pipeline) {
        m_pipeline->set_enlarge(enabled);
    }
}

void StreamPlayer::enter_full_screen() {
    if (!m_window->full_screen()) {
        m_window->toggle_full_screen();
    }
}

void StreamPlayer::show_reconnecting(std::chrono::steady_clock::time_point deadline) {
    m_window->show_reconnecting(deadline);
}

void StreamPlayer::hide_reconnecting() {
    m_window->hide_reconnecting();
}

void StreamPlayer::send(const protocol::ControlMessage& request, std::string_view what) {
    const std::scoped_lock lock{m_session_mutex};
    if (m_session == nullptr) {
        return; // reconnecting: there is nobody to ask
    }
    if (auto sent = m_session->send(request); !sent) {
        log::warning("{} not sent: {}", what, sent.error().describe());
    }
}

void StreamPlayer::request_keyframe() {
    const std::scoped_lock lock{m_session_mutex};
    if (m_session == nullptr) {
        return; // between sessions: the next one starts with a keyframe anyway
    }
    if (auto sent = m_session->send(protocol::KeyframeRequest{}); !sent) {
        log::warning("keyframe request not sent: {}", sent.error().describe());
    }
}

} // namespace viewport::client

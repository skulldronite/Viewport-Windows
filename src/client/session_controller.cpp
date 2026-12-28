#include "client/session_controller.hpp"

#include <windows.h>

#include <shlobj.h>

#include <wil/resource.h>

#include <filesystem>
#include <vector>

#include <chrono>
#include <cstdint>
#include <format>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

#include "client/reconnector.hpp"
#include "client/session_connect.hpp"
#include "client/session_mailbox.hpp"
#include "client/stream_player.hpp"
#include "client/video/video_device.hpp"
#include "common/error.hpp"
#include "common/log.hpp"
#include "crypto/pin.hpp"
#include "crypto/secure_channel.hpp"
#include "net/endpoint.hpp"
#include "protocol/control_messages.hpp"
#include "session/client_session.hpp"
#include "session/resume_slot.hpp"

namespace viewport::client {

namespace {

using Clock = std::chrono::steady_clock;
constexpr std::uint32_t k_kbps_per_mbps = 1000;
constexpr std::uint32_t k_kbps_per_tenth_mbps = 100;

[[nodiscard]] std::string_view codec_name(protocol::Codec codec) noexcept {
    return codec == protocol::Codec::Hevc ? "H.265" : "H.264";
}

} // namespace

namespace {

[[nodiscard]] std::filesystem::path downloads_folder() {
    wil::unique_cotaskmem_string path;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_Downloads, KF_FLAG_DEFAULT, nullptr, &path))) {
        return {};
    }
    return path.get();
}

} // namespace

SessionController::SessionController(View view, std::function<void()> wake)
    : m_view{std::move(view)}, m_wake{std::move(wake)}, m_mailbox{m_wake} {}

SessionController::~SessionController() {
    // The stream and the session first, while everything they report into is alive.
    m_player.reset();
    stop_clipboard();
    m_session.reset();
    m_awake.reset();
    // The workers are joined as the last members go (before m_outcome and the mailbox, which
    // a session they finished reports into when it is discarded); ask them to stop now.
    m_worker.request_stop();
    for (auto& worker : m_retired) {
        worker.request_stop();
    }
}

std::uint64_t SessionController::next_generation() {
    ++m_generation;
    m_mailbox.accept_only(m_generation);
    return m_generation;
}

void SessionController::start_worker(
    std::move_only_function<Outcome(const std::stop_token&)> work
) {
    retire_worker();
    m_worker = std::jthread{[this, work = std::move(work)](const std::stop_token& stop) mutable {
        Outcome outcome = work(stop);
        {
            const std::scoped_lock lock{m_outcome_mutex};
            m_outcome = std::move(outcome);
        }
        m_wake();
    }};
}

void SessionController::retire_worker() {
    if (m_worker.joinable()) {
        m_worker.request_stop();
        m_retired.push_back(std::move(m_worker));
    }
}

void SessionController::connect(const net::Endpoint& host, const crypto::Pin& pin) {
    if (m_stage != Stage::Idle) {
        return;
    }
    const std::uint64_t generation = next_generation();
    set_stage(Stage::Connecting);
    m_view.show_status(std::format("Connecting to {}...", net::to_string(host.address)));
    start_worker([host,
                  pin,
                  quality = m_quality,
                  extras = m_extras,
                  generation,
                  events = session_events(generation)](const std::stop_token& /*stop*/) {
        Outcome outcome{.generation = generation, .session = nullptr, .device = std::nullopt};
        outcome.session = open_connection(host, pin, quality, extras, events, outcome.device);
        return outcome;
    });
}

void SessionController::disconnect() {
    if (m_stage == Stage::Connected) {
        end_session("You disconnected.");
    } else if (m_stage == Stage::Reconnecting) {
        end_session("You stopped reconnecting.");
    }
}

void SessionController::set_keep_awake(bool enabled) {
    m_keep_awake_enabled = enabled;
    update_keep_awake();
}

void SessionController::set_enlarge(bool enabled) {
    m_enlarge_enabled = enabled;
    if (m_player) {
        m_player->set_enlarge(enabled);
    }
}

void SessionController::on_wake() {
    std::optional<Outcome> outcome;
    {
        const std::scoped_lock lock{m_outcome_mutex};
        outcome.swap(m_outcome);
    }
    if (outcome) {
        on_outcome(std::move(*outcome));
    }
    if (std::exchange(m_stream_closed, false)) {
        disconnect();
    }
    if (m_stage == Stage::Connecting || m_stage == Stage::Reconnecting) {
        return; // news from the new session waits until its worker has handed it over
    }
    on_mail(m_mailbox.take());
}

void SessionController::on_outcome(Outcome outcome) {
    if (outcome.generation != m_generation) {
        return; // a worker the user gave up on; its session (if any) is discarded here
    }
    if (!outcome.session) {
        const std::string reason = outcome.session.error().message();
        if (m_stage == Stage::Reconnecting) {
            log::info("reconnecting failed: {}", reason);
            end_session(std::format("The connection to your PC was lost. {}", reason));
        } else {
            set_stage(Stage::Idle);
            m_view.show_status(reason);
        }
        return;
    }
    const bool resumed = m_stage == Stage::Reconnecting;
    m_session = std::move(*outcome.session);
    if (outcome.device) {
        m_device = std::move(*outcome.device);
    }
    set_stage(Stage::Connected);
    share_clipboard();
    if (!resumed) {
        m_view.show_status(
            std::format(
                "Connected to {}. Waiting for the video stream...",
                net::to_string(m_session->host().address)
            )
        );
    }
}

void SessionController::on_mail(SessionMailbox::Mail mail) {
    if (mail.ended) {
        if (mail.resumable && m_player && m_stage == Stage::Connected) {
            log::info("connection lost ({}); reconnecting", mail.status.value_or("no reason"));
            begin_reconnect();
        } else {
            end_session(mail.status.value_or("The session ended."));
        }
        return;
    }
    if (mail.stream_started && m_stage == Stage::Connected) {
        share_bulk();
        if (m_player) {
            attach_stream(*mail.stream_started);
        } else {
            m_view.pc_connected({
                .address = net::to_string(m_session->host().address),
                .name = mail.stream_started->computer_name,
            });
            start_stream(*mail.stream_started);
        }
    }
    if (mail.cursor_shape) {
        m_cursor = std::move(mail.cursor_shape);
        if (m_player) {
            m_player->set_cursor(*m_cursor);
        }
    }
    if (mail.cursor_visible) {
        m_cursor_visible = *mail.cursor_visible;
        if (m_player) {
            m_player->set_cursor_visible(m_cursor_visible);
        }
    }
    if (mail.status) {
        m_view.show_status(*mail.status);
    }
}

void SessionController::start_stream(const protocol::StreamStarted& stream) {
    auto player = StreamPlayer::start(
        m_device,
        m_session->host(),
        stream,
        [this] {
            m_stream_closed = true; // acted on from on_wake, never inside the window's handler
            m_wake();
        },
        [this](std::vector<std::filesystem::path> files, protocol::MouseMove at) {
            m_share.drop({.files = std::move(files), .x = at.x, .y = at.y});
        }
    );
    if (!player) {
        log::error("cannot play the stream: {}", player.error().describe());
        end_session("The video stream could not be shown: " + player.error().message());
        return;
    }
    m_player = std::move(*player);
    m_player->set_enlarge(m_enlarge_enabled);
    if (m_cursor) {
        m_player->set_cursor(*m_cursor);
    }
    m_player->set_cursor_visible(m_cursor_visible);
    attach_stream(stream);
    if (m_quality.match_display && m_player) {
        m_player->enter_full_screen(); // the PC now draws for exactly this screen
    }
    update_keep_awake();
    m_view.show_connect_window(false);
}

void SessionController::attach_stream(const protocol::StreamStarted& stream) {
    if (auto attached = m_player->attach(*m_session, m_session->take_datagram_keys(), stream);
        !attached) {
        log::error("cannot play the stream: {}", attached.error().describe());
        end_session("The video stream could not be shown: " + attached.error().message());
        return;
    }
    m_view.show_status(
        std::format(
            "Showing {} video, {} x {} at {} fps, {}.{} Mbps.",
            codec_name(stream.codec),
            stream.width,
            stream.height,
            stream.frame_rate,
            stream.bitrate_kbps / k_kbps_per_mbps,
            stream.bitrate_kbps % k_kbps_per_mbps / k_kbps_per_tenth_mbps
        )
    );
}

void SessionController::begin_reconnect() {
    crypto::Key key = m_session->take_resume_key();
    const net::Endpoint host = m_session->host();
    m_player->detach();
    stop_clipboard();
    m_session.reset(); // its thread has ended: no goodbye is sent

    const std::uint64_t generation = next_generation();
    const Reconnector plan{Clock::now(), session::k_default_resume_grace};
    m_player->show_reconnecting(plan.deadline());
    set_stage(Stage::Reconnecting);
    m_view.show_status("The connection was lost. Reconnecting...");
    start_worker([plan,
                  host,
                  key = std::move(key),
                  request = make_request(m_device.decoders, m_quality, m_extras),
                  generation,
                  events = session_events(generation)](const std::stop_token& stop) {
        return Outcome{
            .generation = generation,
            .session = resume_session(plan, host, key, request, events, stop),
            .device = std::nullopt,
        };
    });
}

void SessionController::end_session(const std::string& status) {
    retire_worker();
    (void)next_generation(); // whatever the old session still says is ignored
    m_player.reset();
    stop_clipboard();
    m_session.reset(); // says goodbye if it is still connected
    m_device = {};
    m_cursor.reset();
    m_cursor_visible = true;
    m_stream_closed = false;
    set_stage(Stage::Idle);
    update_keep_awake();
    m_view.show_connect_window(true);
    m_view.show_status(status);
}

void SessionController::set_stage(Stage next) {
    m_stage = next;
    if (m_view.stage_changed) {
        m_view.stage_changed(next);
    }
}

session::ClientSessionEvents SessionController::session_events(std::uint64_t generation) {
    auto events = m_mailbox.events(generation);
    // Every piece counts, so they do not go through the mailbox, which keeps only the latest.
    events.clipboard_received = [this](const protocol::ClipboardChunk& chunk) {
        m_clipboard.receive(chunk);
    };
    return events;
}

void SessionController::share_clipboard() {
    if (m_extras.clipboard != protocol::ClipboardMode::TextAndImages) {
        return;
    }
    // Stopped before the session is destroyed, so the pointer stays valid.
    m_clipboard.start([session = m_session.get()](const protocol::ClipboardChunk& chunk) {
        return session->send(chunk).has_value();
    });
}

void SessionController::share_bulk() {
    if (!m_session) {
        return;
    }
    // Stopped before the session is destroyed, so the pointer stays valid.
    m_share.start({
        .connect = [session = m_session.get()] { return session->open_bulk(); },
        .allowed = {},
        .clipboard = m_extras.clipboard == protocol::ClipboardMode::Everything,
        // What is dropped on the PC's tile arrives in this laptop's Downloads folder.
        .drops = {
            .destination = [](std::uint16_t, std::uint16_t) { return downloads_folder(); },
            .as_user = {},
        },
    });
}

void SessionController::stop_clipboard() noexcept {
    m_clipboard.stop();
    m_share.stop();
}

void SessionController::update_keep_awake() {
    const bool wanted = m_keep_awake_enabled && m_player != nullptr;
    if (wanted && !m_awake) {
        m_awake.emplace();
    } else if (!wanted) {
        m_awake.reset();
    }
}

} // namespace viewport::client

#include "client/stream_player.hpp"

#include <windows.h>

#include <algorithm>
#include <cstdint>
#include <format>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <variant>

#include "client/stats_reporter.hpp"
#include "client/ui/stream_window.hpp"
#include "client/video/decoder_choice.hpp"
#include "client/video/diagnostics.hpp"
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
#include "protocol/stream_stats.hpp"
#include "protocol/video_framing.hpp"
#include "session/client_session.hpp"

namespace viewport::client {

namespace {

/// The display's refresh rate in Hz for the monitor showing `window`, 0 if unknown.
[[nodiscard]] DWORD refresh_rate(HWND window) {
    MONITORINFOEXW monitor{};
    monitor.cbSize = sizeof(monitor);
    DEVMODEW mode{};
    mode.dmSize = sizeof(mode);
    if (GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &monitor) == FALSE
        // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-array-to-pointer-decay): Win32 C string
        || EnumDisplaySettingsW(monitor.szDevice, ENUM_CURRENT_SETTINGS, &mode) == FALSE) {
        return 0;
    }
    return mode.dmDisplayFrequency;
}

/// Diagnostics: a key or button press or a wheel step (releases and mouse moves rarely change the
/// picture) starts the "input to next frame" clock, backdated by the time Windows says the
/// message waited in this thread's queue. Called while that message is being handled.
void note_visible_input(Diagnostics& diagnostics, std::span<const protocol::InputEvent> events) {
    if (!std::ranges::any_of(events, protocol::is_press)) {
        return;
    }
    // Both are milliseconds of the same tick count; unsigned subtraction survives its wrap.
    // Keys from the full-screen keyboard hook are not messages: GetMessageTime then belongs to
    // an older message, so long "waits" are not believed (the input then counts from now).
    const auto queued_ms =
        static_cast<DWORD>(GetTickCount()) - static_cast<DWORD>(GetMessageTime());
    constexpr std::uint64_t k_us_per_ms = 1000;
    constexpr DWORD k_believable_ms = 250;
    const std::optional<std::uint64_t> queued_us =
        queued_ms <= k_believable_ms ? std::optional{queued_ms * k_us_per_ms} : std::nullopt;
    diagnostics.on_visible_input(monotonic_microseconds(), queued_us);
}

/// Writes `line` to this log and sends it to the host's log.
void report(const session::ClientSession& session, const std::string& line) {
    log::info("{}", line);
    if (auto sent = session.send(protocol::make_client_log(line)); !sent) {
        log::debug("log line not sent: {}", sent.error().describe());
    }
}

/// Logs (and sends to the host's log) where the stream is decoded, and why.
void report_decoder(const session::ClientSession& session, const VideoDevice& device) {
    if (device.decoder.kind == DecoderKind::Hardware) {
        report(session, std::format("decoding on the GPU ({})", device.adapter_name));
        return;
    }
    report(
        session,
        std::format(
            "decoding on the processor: {} is on the list ({})",
            device.adapter_name,
            device.decoder.reason
        )
    );
}

/// Logs (and sends to the host's log) what the stream is shown on: useful when one laptop
/// behaves differently from another.
void report_environment(
    const session::ClientSession& session,
    const VideoDevice& device,
    HWND window,
    const protocol::StreamStarted& stream,
    bool tearing_supported
) {
    RECT client{};
    GetClientRect(window, &client);
    const std::string line = std::format(
        "environment: GPU {} [{:04X}:{:04X}] (driver {}), display {} Hz, {} DPI, window {} x {}, "
        "stream {} x {} {} at {} kbps, tearing {}",
        device.adapter_name,
        device.vendor_id,
        device.device_id,
        device.driver_version,
        refresh_rate(window),
        GetDpiForWindow(window),
        client.right - client.left,
        client.bottom - client.top,
        stream.width,
        stream.height,
        stream.codec == protocol::Codec::Hevc ? "HEVC" : "H.264",
        stream.bitrate_kbps,
        tearing_supported ? "supported" : "unsupported"
    );
    report(session, line);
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
    player->m_diagnostics = std::make_unique<Diagnostics>();
    Diagnostics* const diagnostics = player->m_diagnostics.get();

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
        statistics,
        diagnostics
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
        statistics,
        diagnostics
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
            .input =
                [media, diagnostics](std::span<const protocol::InputEvent> events) {
                    note_visible_input(*diagnostics, events);
                    media->send_input(events);
                },
        }
    );

    player->m_reporter = StatsReporter::start(*statistics, *diagnostics, session);
    report_environment(
        session, device, player->m_window->handle(), stream, video->tearing_supported()
    );
    report_decoder(session, device);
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

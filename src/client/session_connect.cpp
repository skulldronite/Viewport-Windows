#include "client/session_connect.hpp"

#include <windows.h>

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <utility>

#include "common/log.hpp"
#include "crypto/credential.hpp"

namespace viewport::client {

namespace {

constexpr std::uint8_t k_default_frame_rate = 60;

/// This computer's zoom in percent (the process is per-monitor DPI aware).
[[nodiscard]] std::uint16_t screen_zoom_percent() noexcept {
    constexpr UINT k_percent = 100;
    return static_cast<std::uint16_t>(GetDpiForSystem() * k_percent / USER_DEFAULT_SCREEN_DPI);
}

} // namespace

protocol::StreamRequest make_request(
    const DecoderSupport& decoders, const StreamQuality& quality, const SessionExtras& extras
) noexcept {
    protocol::StreamRequest request{
        .decodes_h264 = decoders.h264,
        .decodes_hevc = decoders.hevc_main,
        .frame_rate = k_default_frame_rate,
        .audio = extras.audio,
        .clipboard = extras.clipboard,
        .separate_tile_icon = extras.separate_tile_icon,
        .send_copies_at_once = extras.send_copies_at_once,
    };
    // Physical pixels: the process is per-monitor DPI aware.
    const PixelSize screen{
        .width = static_cast<std::uint16_t>(GetSystemMetrics(SM_CXSCREEN)),
        .height = static_cast<std::uint16_t>(GetSystemMetrics(SM_CYSCREEN)),
    };
    apply_quality(request, quality, screen, screen_zoom_percent());
    return request;
}

SessionResult open_connection(
    const net::Endpoint& host,
    const crypto::Pin& pin,
    const StreamQuality& quality,
    const SessionExtras& extras,
    const session::ClientSessionEvents& events,
    std::optional<VideoDevice>& device
) {
    auto created = create_video_device();
    if (!created) {
        log::error("no video device: {}", created.error().describe());
        return make_unexpected(
            ErrorKind::Unsupported, "This computer's graphics cannot show the video stream."
        );
    }
    if (!created->decoders.h264 && !created->decoders.hevc_main) {
        return make_unexpected(
            ErrorKind::Unsupported,
            "This computer's graphics cannot decode H.264 or H.265 video in hardware."
        );
    }
    const auto request = make_request(created->decoders, quality, extras);
    device = std::move(*created);
    return session::ClientSession::connect(
        host, crypto::Credential::from_pin(pin), request, events
    );
}

SessionResult resume_session(
    Reconnector plan,
    const net::Endpoint& host,
    const crypto::Key& key,
    const protocol::StreamRequest& request,
    const session::ClientSessionEvents& events,
    const std::stop_token& stop
) {
    using Clock = std::chrono::steady_clock;
    std::mutex mutex;
    std::condition_variable_any sleeper;
    for (int attempt = 1;; ++attempt) {
        {
            std::unique_lock lock{mutex};
            sleeper.wait_until(lock, stop, plan.next_attempt(), [] { return false; });
        }
        if (stop.stop_requested()) {
            return make_unexpected(ErrorKind::Closed, "Reconnecting was cancelled.");
        }
        const auto started = Clock::now();
        if (started >= plan.deadline()) {
            return make_unexpected(ErrorKind::Refused, "The host PC stopped waiting for this PC.");
        }
        auto session = session::ClientSession::connect(
            host, crypto::Credential::from_resume_key(key), request, events
        );
        if (session) {
            log::info("reconnected after {} attempt(s)", attempt);
            return session;
        }
        log::info("reconnect attempt {} failed: {}", attempt, session.error().describe());
        if (!plan.on_failure(session.error(), started, Clock::now())) {
            return std::unexpected{session.error()};
        }
    }
}

} // namespace viewport::client

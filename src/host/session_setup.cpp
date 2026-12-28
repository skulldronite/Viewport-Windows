#include "host/session_setup.hpp"

#include <windows.h>

#include <array>
#include <string>
#include <string_view>

#include "common/error.hpp"
#include "common/log.hpp"
#include "common/text.hpp"
#include "host/broker/stream_config.hpp"

namespace viewport::host {

void send_pointer(session::HostServer& server, const PointerUpdate& pointer) {
    if (pointer.shape) {
        if (auto sent = server.send_to_client(*pointer.shape); !sent) {
            log::debug("cursor shape not sent: {}", sent.error().describe());
        }
    }
    if (pointer.visible) {
        const protocol::CursorVisibility visibility{.visible = *pointer.visible};
        if (auto sent = server.send_to_client(visibility); !sent) {
            log::debug("cursor visibility not sent: {}", sent.error().describe());
        }
    }
}

protocol::StreamStarted start_video(
    HostMedia& media, HostWindow& view, const protocol::StreamRequest& request, SourceSize source
) {
    auto started = media.start_video(request, source);
    if (started) {
        return *started;
    }
    log::error("video could not start: {}", started.error().describe());
    view.show_event("Video could not start: " + started.error().message());
    constexpr EncoderSupport k_any{.h264 = true, .hevc = true};
    protocol::StreamStarted stream = choose_stream(
        request, source, choose_codec(request, k_any).value_or(protocol::Codec::H264)
    );
    stream.video_problem = started.error().message();
    return stream;
}

bool configure_audio(HostMedia& media, HostWindow& view, bool wanted) {
    if (!wanted) {
        media.stop_audio();
        return false;
    }
    if (auto started = media.start_audio(); !started) {
        log::error("audio could not start: {}", started.error().describe());
        view.show_event("Sound could not start: " + started.error().message());
        return false;
    }
    return true;
}

std::string computer_name() {
    std::array<wchar_t, MAX_PATH> name{};
    auto length = static_cast<DWORD>(name.size());
    if (GetComputerNameExW(ComputerNamePhysicalDnsHostname, name.data(), &length) == FALSE) {
        return {};
    }
    return to_utf8(std::wstring_view{name.data(), length}).value_or("");
}

void lock_pc(HostWindow& view) {
    if (LockWorkStation() == FALSE) {
        const Error error = last_win32_error("LockWorkStation");
        view.show_event("The PC could not be locked: " + error.message());
    }
}

} // namespace viewport::host

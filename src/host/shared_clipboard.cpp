#include "host/shared_clipboard.hpp"

#include <windows.h>

#include <memory>
#include <utility>

#include "common/error.hpp"
#include "protocol/control_messages.hpp"
#include "session/control_channel.hpp"

namespace viewport::host {

namespace {

[[nodiscard]] bool at_the_console() noexcept {
    DWORD session = 0;
    return ProcessIdToSessionId(GetCurrentProcessId(), &session) != FALSE
           && session == WTSGetActiveConsoleSessionId();
}

} // namespace

void SharedClipboard::configure(protocol::ClipboardMode mode) {
    m_mode.store(mode);
    if (mode != protocol::ClipboardMode::Everything) {
        m_share.stop();
    }
    if (mode != protocol::ClipboardMode::TextAndImages) {
        m_sync.stop();
        return;
    }
    m_sync.start([this](const protocol::ClipboardChunk& chunk) {
        return at_the_console() && m_send(chunk);
    });
}

void SharedClipboard::connected(std::unique_ptr<session::ControlChannel> channel) {
    if (m_mode.load() != protocol::ClipboardMode::Everything) {
        return; // closing it tells the laptop
    }
    m_share.start({
        .connect = [link = std::move(channel)] mutable
            -> Result<std::unique_ptr<session::ControlChannel>> { return std::move(link); },
        .allowed = [] { return at_the_console(); },
    });
}

void SharedClipboard::receive(const protocol::ClipboardChunk& chunk) {
    if (at_the_console()) {
        m_sync.receive(chunk);
    }
}

void SharedClipboard::stop() noexcept {
    m_mode.store(protocol::ClipboardMode::Off);
    m_share.stop();
    m_sync.stop();
}

} // namespace viewport::host

#include "host/shared_clipboard.hpp"

#include <windows.h>

#include <memory>
#include <utility>
#include <vector>

#include "common/error.hpp"
#include "host/drop/drop_destination.hpp"
#include "host/drop/shell_user.hpp"
#include "host/drop/tile_messages.hpp"
#include "protocol/control_messages.hpp"
#include "session/control_channel.hpp"

namespace viewport::host {

namespace {

[[nodiscard]] bool at_the_console() noexcept {
    DWORD session = 0;
    return ProcessIdToSessionId(GetCurrentProcessId(), &session) != FALSE
           && session == WTSGetActiveConsoleSessionId();
}

/// What the tile is told about something it sent.
[[nodiscard]] drop::TileStatus tile_status(const clipboard::SentDrop& sent) noexcept {
    drop::TileState state = drop::TileState::Sending;
    if (sent.state == clipboard::SentState::Saved) {
        state = drop::TileState::Saved;
    } else if (sent.state == clipboard::SentState::Cancelled) {
        state = drop::TileState::Cancelled;
    } else if (sent.state == clipboard::SentState::Failed) {
        state = drop::TileState::Failed;
    }
    return {.ticket = sent.ticket, .state = state, .done = sent.done, .total = sent.total};
}

} // namespace

void SharedClipboard::report_drops_to(drop::DropTile& tile) {
    m_report = [&tile](const clipboard::SentDrop& sent) {
        tile.report(tile_status(sent));
    };
    m_listed = [&tile](std::uint32_t ticket, std::span<const protocol::OfferedFile> files) {
        tile.listed(ticket, files);
    };
}

void SharedClipboard::configure(protocol::ClipboardMode mode, bool at_once) {
    m_mode.store(mode);
    m_at_once.store(at_once);
    m_share.stop(); // the laptop opens a new bulk connection for each stream
    if (mode != protocol::ClipboardMode::TextAndImages) {
        m_sync.stop();
        return;
    }
    m_sync.start([this](const protocol::ClipboardChunk& chunk) {
        return at_the_console() && m_send(chunk);
    });
}

void SharedClipboard::connected(std::unique_ptr<session::ControlChannel> channel) {
    clipboard::ShareOptions options{
        .connect = [link = std::move(channel)] mutable
            -> Result<std::unique_ptr<session::ControlChannel>> { return std::move(link); },
        .allowed = [] { return at_the_console(); },
        .clipboard = m_mode.load() == protocol::ClipboardMode::Everything,
        .drops =
            {
                .destination = &drop::drop_destination,
                .as_user = &drop::act_as_shell_user,
                .report = m_report,
                .listed = m_listed,
            },
    };
    if (m_at_once.load()) { // else what the laptop copied crosses when it is pasted
        options.copy_ahead_root = &drop::shell_user_cache;
    }
    m_share.start(std::move(options));
}

bool SharedClipboard::drop(std::uint32_t ticket, std::vector<std::filesystem::path> files) {
    return m_share.drop({.files = std::move(files), .ticket = ticket});
}

void SharedClipboard::cancel_drop(std::uint32_t ticket) {
    m_share.cancel_drop(ticket);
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

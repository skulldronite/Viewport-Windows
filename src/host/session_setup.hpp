// What the host does when the laptop asks for something during a session.

#pragma once

#include <string>

#include "host/broker/host_media.hpp"
#include "host/ui/host_window.hpp"
#include "host/video/pointer_shape.hpp"
#include "protocol/control_messages.hpp"
#include "session/host_server.hpp"

namespace viewport::host {

/// Tells the client how the host's mouse pointer looks now.
void send_pointer(session::HostServer& server, const PointerUpdate& pointer);

/// Starts the video the client asked for; returns the stream as configured. If it cannot start,
/// the client is told what it would have been and why there is no picture.
[[nodiscard]] protocol::StreamStarted start_video(
    HostMedia& media, HostWindow& view, const protocol::StreamRequest& request, SourceSize source
);

/// Starts or stops sending the PC's sound as the client asked; true if it is being sent.
[[nodiscard]] bool configure_audio(HostMedia& media, HostWindow& view, bool wanted);

/// This PC's name, as Windows shows it; empty if it cannot be read.
[[nodiscard]] std::string computer_name();

void lock_pc(HostWindow& view);

} // namespace viewport::host

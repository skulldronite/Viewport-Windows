// The blocking half of the client's session logic: what to ask the host for, the first
// connection and getting a lost one back. The SessionController runs these on its worker thread.

#pragma once

#include <memory>
#include <optional>
#include <stop_token>

#include "client/reconnector.hpp"
#include "client/stream_quality.hpp"
#include "client/video/video_device.hpp"
#include "common/error.hpp"
#include "crypto/pin.hpp"
#include "net/endpoint.hpp"
#include "protocol/control_messages.hpp"
#include "session/client_session.hpp"

namespace viewport::client {

using SessionResult = Result<std::unique_ptr<session::ClientSession>>;

/// What the client asks for: the picture the user chose, in a codec its GPU decodes, with the
/// PC's sound if the user wants it.
[[nodiscard]] protocol::StreamRequest
make_request(const DecoderSupport& decoders, const StreamQuality& quality, bool audio) noexcept;

/// Finds the decoders (returned in `device`), then connects with the PIN.
[[nodiscard]] SessionResult open_connection(
    const net::Endpoint& host,
    const crypto::Pin& pin,
    const StreamQuality& quality,
    bool audio,
    const session::ClientSessionEvents& events,
    std::optional<VideoDevice>& device
);

/// Tries the lost session again, as `plan` says, until it is back, the host refuses, time runs
/// out or `stop` is requested.
[[nodiscard]] SessionResult resume_session(
    Reconnector plan,
    const net::Endpoint& host,
    const crypto::Key& key,
    const protocol::StreamRequest& request,
    const session::ClientSessionEvents& events,
    const std::stop_token& stop
);

} // namespace viewport::client

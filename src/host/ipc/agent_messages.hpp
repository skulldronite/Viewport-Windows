// Messages on the pipe between the host window (the broker) and the agent that works on the
// desktop. Commands go to the agent and events come back; together they carry the HostEngine
// interface across processes.
//
// Wire format of one message: u8 type, then that type's payload; all integers little-endian.
// The pipe frames each message. Decoding is strict: unknown types, out-of-range values and
// trailing bytes are rejected, although both ends are copies of the same exe.

#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <variant>
#include <vector>

#include "common/error.hpp"
#include "host/broker/stream_config.hpp"
#include "host/video/pointer_shape.hpp"
#include "protocol/constants.hpp"
#include "protocol/control_messages.hpp"
#include "protocol/input_events.hpp"
#include "protocol/video_framing.hpp"

namespace viewport::host::ipc {

/// The largest message is a video frame behind its short header.
inline constexpr std::size_t k_max_message_size = std::size_t{protocol::k_max_frame_size} + 64U;
inline constexpr std::size_t k_max_input_events = 1024;
/// Longer failure texts are cut.
inline constexpr std::size_t k_max_failure_text_bytes = 1024;

// --- Commands (broker -> agent) ----------------------------------------------------------------
// Those with a request_id are answered by a Reply carrying it, once the work is done.

struct StartVideo {
    std::uint32_t request_id = 0;
    protocol::StreamRequest request;
    SourceSize source;
};

/// Once answered, no further VideoFrame or PointerChanged follows.
struct StopVideo {
    std::uint32_t request_id = 0;
};

struct RequestKeyframe {};

struct StartAudio {
    std::uint32_t request_id = 0;
};

/// Once answered, no further AudioPayload follows.
struct StopAudio {
    std::uint32_t request_id = 0;
};

struct ApplyInput {
    std::vector<protocol::InputEvent> events; ///< 1..k_max_input_events, in order.
};

struct ReleaseInput {};

using AgentCommand = std::variant<
    StartVideo,
    StopVideo,
    RequestKeyframe,
    StartAudio,
    StopAudio,
    ApplyInput,
    ReleaseInput>;

// --- Events (agent -> broker) ------------------------------------------------------------------

/// A command succeeded and has nothing to report.
struct Done {
    bool operator==(const Done&) const = default;
};

/// Why a command failed: an Error's parts.
struct Failure {
    ErrorKind kind = ErrorKind::Internal;
    std::int64_t native_code = 0;
    std::string message;

    bool operator==(const Failure&) const = default;
};

struct Reply {
    std::uint32_t request_id = 0;
    /// StreamStarted answers a StartVideo that worked.
    std::variant<Done, protocol::StreamStarted, Failure> outcome;
};

/// One encoded frame. `data` borrows from the caller or from the decoded message.
struct VideoFrame {
    protocol::FrameInfo info;
    std::span<const std::byte> data;
};

/// One Audio datagram payload. `data` borrows as in VideoFrame.
struct AudioPayload {
    std::span<const std::byte> data;
};

struct PointerChanged {
    PointerUpdate update; ///< Never empty.
};

using AgentEvent = std::variant<Reply, VideoFrame, AudioPayload, PointerChanged>;

/// The message must be valid (as the matching decode function would accept).
[[nodiscard]] std::vector<std::byte> encode_command(const AgentCommand& command);
[[nodiscard]] std::vector<std::byte> encode_event(const AgentEvent& event);

/// Parse exactly one message; fail with ErrorKind::Protocol on anything malformed. The spans of
/// a decoded event point into `bytes`.
[[nodiscard]] Result<AgentCommand> decode_command(std::span<const std::byte> bytes);
[[nodiscard]] Result<AgentEvent> decode_event(std::span<const std::byte> bytes);

} // namespace viewport::host::ipc

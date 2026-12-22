// What the host does with the desktop itself: capture and encode the picture, record the sound
// and inject the client's input. The networking side (HostMedia) only ever talks to this
// interface, so the work can run in this process (LocalEngine) or in the SYSTEM agent.

#pragma once

#include <cstddef>
#include <functional>
#include <span>

#include "common/error.hpp"
#include "host/broker/stream_config.hpp"
#include "host/video/pointer_shape.hpp"
#include "protocol/control_messages.hpp"
#include "protocol/input_events.hpp"
#include "protocol/video_framing.hpp"

namespace viewport::host {

/// Where an engine delivers what it produces. Each is called on one of the engine's threads and
/// sits on the latency path: keep it fast.
struct EngineOutputs {
    /// Each encoded video frame.
    std::function<void(const protocol::FrameInfo&, std::span<const std::byte>)> frame;
    /// Each Audio datagram payload (protocol/audio_packet.hpp).
    std::function<void(std::span<const std::byte>)> audio;
    /// Mouse pointer changes while video runs. May be empty.
    std::function<void(const PointerUpdate&)> pointer;
};

/// Every method is safe from any thread. After stop_video() or stop_audio() returns, the
/// corresponding output is not running and will not be called again until the next start.
class HostEngine {
public:
    HostEngine() = default;
    HostEngine(const HostEngine&) = delete;
    HostEngine& operator=(const HostEngine&) = delete;
    HostEngine(HostEngine&&) = delete;
    HostEngine& operator=(HostEngine&&) = delete;
    virtual ~HostEngine() = default;

    /// Sets where output goes. Call it before starting anything.
    virtual void connect_outputs(EngineOutputs outputs) = 0;

    /// Starts, or restarts with new settings, the video stream: what `request` asks for, from a
    /// desktop of `source` size. Returns the stream as configured.
    [[nodiscard]] virtual Result<protocol::StreamStarted>
    start_video(const protocol::StreamRequest& request, SourceSize source) = 0;
    virtual void stop_video() = 0;
    virtual void request_keyframe() noexcept = 0;

    /// Starts recording the PC's sound, unless it already is.
    [[nodiscard]] virtual Status start_audio() = 0;
    virtual void stop_audio() = 0;

    /// Injects the client's input events in order.
    virtual void apply_input(std::span<const protocol::InputEvent> events) = 0;
    /// Releases every key and mouse button the client is holding.
    virtual void release_input() = 0;
};

} // namespace viewport::host

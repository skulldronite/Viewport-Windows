// Decides which received frames may reach the decoder, and when to ask the host for a keyframe.
//
// A decoder can only start, or recover from a gap, at a keyframe. Until one arrives every frame
// is dropped and a keyframe is requested, at most once per k_request_interval so a slow keyframe
// does not trigger a flood of requests.

#pragma once

#include <chrono>
#include <cstdint>
#include <optional>

namespace viewport::client {

class KeyframeGate {
public:
    static constexpr std::chrono::milliseconds k_request_interval{250};

    struct Decision {
        bool decode = false;           ///< Pass this frame to the decoder.
        bool request_keyframe = false; ///< Ask the host for a keyframe now.
    };

    /// `frames_skipped`: frames lost before this one (from the reassembler).
    [[nodiscard]] Decision on_frame(
        bool keyframe, std::uint32_t frames_skipped, std::chrono::steady_clock::time_point now
    );

    /// The decoder reported an error: wait for the next keyframe.
    void on_decode_error() noexcept { m_waiting = true; }

    [[nodiscard]] bool waiting_for_keyframe() const noexcept { return m_waiting; }

private:
    bool m_waiting = true;
    std::optional<std::chrono::steady_clock::time_point> m_last_request;
};

} // namespace viewport::client

// Plays sound very slightly faster or slower than it was recorded.
//
// The PC records and the laptop plays with two separate clocks, which never run at exactly the
// same speed (typically 0.01 % apart: about 4 ms per minute). Left alone, the jitter buffer would
// slowly fill up (more delay) or run dry (gaps). The player measures how full the buffer is and
// nudges the playback speed by at most 0.5 % (too little to hear) to keep it at its target.
//
// Changing speed means reading between the recorded samples. A windowed-sinc polyphase filter
// does that without touching the sound: flat to beyond 18 kHz at every position in between,
// where drawing a straight line between neighbours would dull the treble by an amount that
// drifts with the position. At speed 1 from a sample position the samples pass through as they
// are.
//
// Samples are interleaved stereo floats. Not thread-safe.

#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace viewport::client {

/// Largest change of playback speed: 0.5 %.
inline constexpr double k_max_speed_change = 0.005;

/// Stereo pairs the filter reads on each side of the position it computes.
inline constexpr std::size_t k_resampler_half_taps = 24;

/// Playback speed for a jitter buffer holding `average_depth` frames on average when it should
/// hold `target`: 1.0 when on target, faster when too full, slower when too empty. The buffer
/// is refilled in steps of one frame, so on target it averages half a frame less than `target`.
[[nodiscard]] double playback_speed(double average_depth, double target) noexcept;

class DriftResampler {
public:
    DriftResampler();

    /// Appends recorded sound.
    void push(std::span<const float> samples);

    /// Fills as much of `output` as the sound pushed so far allows, consuming it at `speed`
    /// (1.0: unchanged). The last k_resampler_half_taps pairs pushed stay back until more
    /// arrives (0.5 ms at 48 kHz). Returns the number of floats written (always a whole number
    /// of stereo pairs).
    [[nodiscard]] std::size_t pull(std::span<float> output, double speed);

private:
    /// Starts with the pairs the filter still needs from before the read position.
    std::vector<float> m_input;
    /// Read position in m_input in stereo pairs, with 32 fractional bits: exact, so the output
    /// does not depend on how the sound was split into calls.
    std::uint64_t m_position;
};

} // namespace viewport::client

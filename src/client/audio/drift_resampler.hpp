// Plays sound very slightly faster or slower than it was recorded.
//
// The PC records and the laptop plays with two separate clocks, which never run at exactly the
// same speed (typically 0.01 % apart: about 4 ms per minute). Left alone, the jitter buffer would
// slowly fill up (more delay) or run dry (gaps). The player measures how full the buffer is and
// nudges the playback speed by at most 0.5 % (too little to hear) to keep it at its target.
//
// Samples are interleaved stereo floats. Not thread-safe.

#pragma once

#include <cstddef>
#include <span>
#include <vector>

namespace viewport::client {

/// Largest change of playback speed: 0.5 %.
inline constexpr double k_max_speed_change = 0.005;

/// Playback speed for a jitter buffer holding `average_depth` frames on average when it should
/// hold `target`: 1.0 when on target, faster when too full, slower when too empty. The buffer
/// is refilled in steps of one frame, so on target it averages half a frame less than `target`.
[[nodiscard]] double playback_speed(double average_depth, double target) noexcept;

class DriftResampler {
public:
    /// Appends recorded sound.
    void push(std::span<const float> samples);

    /// Fills as much of `output` as the sound pushed so far allows, consuming it at `speed`
    /// (1.0: unchanged). Returns the number of floats written (always a whole number of stereo
    /// pairs).
    [[nodiscard]] std::size_t pull(std::span<float> output, double speed);

private:
    std::vector<float> m_input;
    double m_position = 0.0; ///< Read position in m_input, in stereo pairs.
};

} // namespace viewport::client

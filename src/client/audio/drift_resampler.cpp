#include "client/audio/drift_resampler.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <span>

namespace viewport::client {

namespace {

constexpr std::size_t k_channels = 2;
/// Speed change per frame of difference from the target: a buffer 2.5 frames (25 ms) off
/// target plays at the full 0.5 %, which removes the difference in about 5 s.
constexpr double k_speed_per_frame = 0.002;

} // namespace

double playback_speed(double average_depth, double target) noexcept {
    constexpr double k_refill_step = 0.5;
    const double excess = average_depth - (target - k_refill_step);
    return 1.0 + std::clamp(excess * k_speed_per_frame, -k_max_speed_change, k_max_speed_change);
}

void DriftResampler::push(std::span<const float> samples) {
    m_input.insert(m_input.end(), samples.begin(), samples.end());
}

std::size_t DriftResampler::pull(std::span<float> output, double speed) {
    const std::size_t available = m_input.size() / k_channels;
    auto out = output.begin();
    while (std::distance(out, output.end()) >= static_cast<std::ptrdiff_t>(k_channels)) {
        const auto index = static_cast<std::size_t>(m_position);
        // Interpolating needs the pair after `index` too.
        if (index + 1 >= available) {
            break;
        }
        const auto fraction = static_cast<float>(m_position - std::floor(m_position));
        for (std::size_t channel = 0; channel < k_channels; ++channel) {
            const float here = m_input.at((index * k_channels) + channel);
            const float after = m_input.at(((index + 1) * k_channels) + channel);
            *out++ = here + ((after - here) * fraction);
        }
        m_position += speed;
    }
    // Drop what has been played, keeping the pair the next output starts from.
    const auto consumed = std::min(static_cast<std::size_t>(m_position), available);
    m_input.erase(
        m_input.begin(), m_input.begin() + static_cast<std::ptrdiff_t>(consumed * k_channels)
    );
    m_position -= static_cast<double>(consumed);
    return static_cast<std::size_t>(std::distance(output.begin(), out));
}

} // namespace viewport::client

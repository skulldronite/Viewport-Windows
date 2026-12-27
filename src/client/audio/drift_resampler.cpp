#include "client/audio/drift_resampler.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <span>
#include <vector>

namespace viewport::client {

namespace {

constexpr std::size_t k_channels = 2;
/// Speed change per frame of difference from the target: a buffer 2.5 frames (25 ms) off
/// target plays at the full 0.5 %, which removes the difference in about 5 s.
constexpr double k_speed_per_frame = 0.002;

constexpr std::size_t k_taps = 2 * k_resampler_half_taps;
/// Pairs kept from before the read position.
constexpr std::size_t k_history = k_resampler_half_taps - 1;
/// Positions between two samples the filter is worked out for; values in between are blended.
constexpr unsigned k_phase_bits = 9;
constexpr std::size_t k_phases = std::size_t{1} << k_phase_bits;
constexpr unsigned k_fraction_bits = 32;
constexpr unsigned k_blend_bits = k_fraction_bits - k_phase_bits;
constexpr double k_one = static_cast<double>(std::uint64_t{1} << k_fraction_bits);
/// Shape of the Kaiser window: ripple and stop band around -80 dB.
constexpr double k_kaiser_beta = 8.0;

using Phase = std::array<float, k_taps>;

/// A whole number of pairs as a read position.
[[nodiscard]] constexpr std::uint64_t to_position(std::size_t pairs) noexcept {
    return std::uint64_t{pairs} << k_fraction_bits;
}

/// The filter for every position `offset` (0 to 1) after a sample: a sinc cut off at the
/// Nyquist frequency under a Kaiser window, scaled to leave a constant signal unchanged.
[[nodiscard]] Phase make_phase(double offset) {
    std::array<double, k_taps> taps{};
    double sum = 0.0;
    for (std::size_t tap = 0; tap < k_taps; ++tap) {
        // Distance from the wanted position to the sample this tap reads.
        const double distance = static_cast<double>(tap) - static_cast<double>(k_history) - offset;
        // Exactly zero at whole distances, so that samples pass through unchanged at their own
        // positions.
        double sinc = distance == 0.0 ? 1.0 : 0.0;
        if (distance != std::round(distance)) {
            sinc = std::sin(std::numbers::pi * distance) / (std::numbers::pi * distance);
        }
        const double edge = distance / static_cast<double>(k_resampler_half_taps);
        const double window =
            std::cyl_bessel_i(0.0, k_kaiser_beta * std::sqrt(std::max(0.0, 1.0 - (edge * edge))));
        taps.at(tap) = sinc * window;
        sum += taps.at(tap);
    }
    Phase phase{};
    std::ranges::transform(taps, phase.begin(), [sum](double tap) {
        return static_cast<float>(tap / sum);
    });
    return phase;
}

/// One filter per phase, and one more so that the last can be blended with its successor.
[[nodiscard]] const std::vector<Phase>& filter_bank() {
    static const std::vector<Phase> k_bank = [] {
        std::vector<Phase> phases;
        phases.reserve(k_phases + 1);
        for (std::size_t index = 0; index <= k_phases; ++index) {
            phases.push_back(
                make_phase(static_cast<double>(index) / static_cast<double>(k_phases))
            );
        }
        return phases;
    }();
    return k_bank;
}

} // namespace

double playback_speed(double average_depth, double target) noexcept {
    constexpr double k_refill_step = 0.5;
    const double excess = average_depth - (target - k_refill_step);
    return 1.0 + std::clamp(excess * k_speed_per_frame, -k_max_speed_change, k_max_speed_change);
}

// Silence stands in for the sound before the first sample.
DriftResampler::DriftResampler()
    : m_input(k_history * k_channels, 0.0F), m_position{to_position(k_history)} {
    (void)filter_bank(); // built here, not on the first sound
}

void DriftResampler::push(std::span<const float> samples) {
    m_input.insert(m_input.end(), samples.begin(), samples.end());
}

std::size_t DriftResampler::pull(std::span<float> output, double speed) {
    const std::vector<Phase>& bank = filter_bank();
    const auto step = static_cast<std::uint64_t>(std::llround(speed * k_one));
    const std::size_t available = m_input.size() / k_channels;
    const std::span<const float> input{m_input};
    std::size_t written = 0;
    auto out = output.begin();
    for (; written + k_channels <= output.size(); written += k_channels) {
        const auto index = static_cast<std::size_t>(m_position >> k_fraction_bits);
        if (index + k_resampler_half_taps >= available) {
            break;
        }
        const auto fraction = static_cast<std::uint32_t>(m_position);
        const std::size_t phase = fraction >> k_blend_bits;
        const float blend = static_cast<float>(fraction & ((1U << k_blend_bits) - 1U))
                            / static_cast<float>(1U << k_blend_bits);
        const Phase& low = bank.at(phase);
        const Phase& high = bank.at(phase + 1);
        const auto window = input.subspan((index - k_history) * k_channels, k_taps * k_channels);
        float left = 0.0F;
        float right = 0.0F;
        auto sample = window.begin();
        for (std::size_t tap = 0; tap < k_taps; ++tap) {
            const float weight = low.at(tap) + ((high.at(tap) - low.at(tap)) * blend);
            left += *sample++ * weight;
            right += *sample++ * weight;
        }
        *out++ = left;
        *out++ = right;
        m_position += step;
    }
    // Drop what the filter will not read again.
    const auto index = static_cast<std::size_t>(m_position >> k_fraction_bits);
    const std::size_t consumed = std::min(index - k_history, available);
    m_input.erase(
        m_input.begin(), m_input.begin() + static_cast<std::ptrdiff_t>(consumed * k_channels)
    );
    m_position -= to_position(consumed);
    return written;
}

} // namespace viewport::client

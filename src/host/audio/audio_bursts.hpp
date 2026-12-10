// Decides, frame by frame, what the host sends of the PC's sound.
//
// Nothing is sent while the PC is silent. Sound starts a new burst (numbered, so the client can
// tell it from a long loss); after the sound stops, k_silence_tail_frames more frames are sent
// so the client's playback ends on true silence, then sending stops.

#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <span>

namespace viewport::host {

/// Silent frames still sent after sound stops: 200 ms.
inline constexpr std::uint32_t k_silence_tail_frames = 20;

/// Quieter than this counts as silence: about -96 dB, below what 16-bit audio can express.
inline constexpr float k_silence_level = 1.0F / 65'536.0F;

[[nodiscard]] inline bool is_silent(std::span<const float> frame) noexcept {
    return std::ranges::all_of(frame, [](float value) {
        return std::fabs(value) < k_silence_level;
    });
}

class AudioBursts {
public:
    struct Decision {
        bool send = false;      ///< Encode and send this frame.
        bool new_burst = false; ///< It is the first frame of a burst.
        std::uint8_t burst = 0;
        std::uint32_t sequence = 0;
    };

    [[nodiscard]] constexpr Decision on_frame(bool silent) noexcept {
        if (silent) {
            if (!m_active) {
                return {};
            }
            if (++m_silent_frames > k_silence_tail_frames) {
                m_active = false;
                return {};
            }
        } else {
            m_silent_frames = 0;
        }
        const bool new_burst = !m_active;
        if (new_burst) {
            m_active = true;
            ++m_burst;
            m_sequence = 0;
        }
        return Decision{
            .send = true,
            .new_burst = new_burst,
            .burst = m_burst,
            .sequence = m_sequence++,
        };
    }

private:
    bool m_active = false;
    std::uint8_t m_burst = 0;
    std::uint32_t m_sequence = 0;
    std::uint32_t m_silent_frames = 0;
};

} // namespace viewport::host

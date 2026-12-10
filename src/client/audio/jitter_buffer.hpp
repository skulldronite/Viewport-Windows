// Holds the PC's sound for a few frames before it is played, so packets that arrive unevenly
// over Wi-Fi still play smoothly. (Video needs no such buffer: a late picture is replaced by the
// next one, but sound must not have gaps.)
//
// Playback of a burst starts once `target()` frames are waiting (30 ms at first). Each 10 ms the
// player asks next(): the frame due now; "lost" if it never came but later ones did (the decoder
// then makes it up); or silence if nothing is waiting. Running dry in the middle of a burst
// raises the target by one frame (up to 80 ms); 30 s without that lowers it again.
//
// The previous-frame copy in each packet fills a single lost datagram. Packets of an older burst
// are ignored. Not thread-safe: the player guards it.

#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <vector>

#include "protocol/audio_packet.hpp"

namespace viewport::client {

class JitterBuffer {
public:
    static constexpr std::size_t k_min_target = 3;
    static constexpr std::size_t k_max_target = 8;
    /// Frames played without running dry before the target is lowered: 30 s.
    static constexpr std::uint32_t k_calm_frames = 3'000;
    /// Most frames kept; anything beyond is a burst far ahead of playback.
    static constexpr std::size_t k_capacity = 64;

    enum class Kind : std::uint8_t {
        Silence, ///< Nothing to play.
        Frame,   ///< Decode `frame`.
        Lost,    ///< The frame due now is missing: conceal it.
    };

    struct Next {
        Kind kind = Kind::Silence;
        std::span<const std::byte> frame; ///< Valid until the next call to next().
        bool new_burst = false;           ///< First frame of a burst: reset the decoder first.
    };

    struct Counters {
        std::uint64_t played = 0;    ///< Frames that arrived in time.
        std::uint64_t lost = 0;      ///< Frames concealed.
        std::uint64_t late = 0;      ///< Frames that arrived after their turn.
        std::uint64_t underruns = 0; ///< Times playback ran dry mid-burst.
    };

    void push(const protocol::AudioPacket& packet);
    [[nodiscard]] Next next();

    /// Frames waiting to be played (while playing; 0 otherwise).
    [[nodiscard]] std::size_t depth() const noexcept;
    [[nodiscard]] std::size_t target() const noexcept { return m_target; }
    [[nodiscard]] bool playing() const noexcept { return m_playing; }
    [[nodiscard]] const Counters& counters() const noexcept { return m_counters; }

private:
    void start_burst(std::uint8_t burst);
    void store(std::uint32_t sequence, std::span<const std::byte> frame);

    std::optional<std::uint8_t> m_burst;
    std::map<std::uint32_t, std::vector<std::byte>> m_frames;
    std::vector<std::byte> m_current; ///< The frame handed out by next().
    std::uint32_t m_next = 0;         ///< Sequence number due next.
    bool m_playing = false;
    bool m_new_burst = false; ///< The next frame played starts a burst.
    bool m_ran_dry = false;   ///< Playback stopped for lack of frames in this burst.
    bool m_last_audible = false;
    std::size_t m_target = k_min_target;
    std::uint32_t m_calm = 0; ///< Frames played since the last underrun.
    Counters m_counters;
};

} // namespace viewport::client

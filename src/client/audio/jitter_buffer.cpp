#include "client/audio/jitter_buffer.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

#include "protocol/audio_packet.hpp"

namespace viewport::client {

namespace {

/// True if burst number `candidate` comes after `current` (they wrap around at 256).
[[nodiscard]] constexpr bool is_newer_burst(std::uint8_t candidate, std::uint8_t current) {
    constexpr std::uint8_t k_half = 128;
    const auto distance = static_cast<std::uint8_t>(candidate - current);
    return distance != 0 && distance < k_half;
}

} // namespace

void JitterBuffer::push(const protocol::AudioPacket& packet) {
    if (!m_burst || is_newer_burst(packet.burst, *m_burst)) {
        start_burst(packet.burst);
    } else if (packet.burst != *m_burst) {
        return; // a straggler from an earlier burst
    }
    if (packet.sequence < m_next) {
        ++m_counters.late;
        return;
    }
    if (std::exchange(m_ran_dry, false)) {
        // More of the burst arrived after playback ran out: the buffer was too small.
        ++m_counters.underruns;
        m_target = std::min(m_target + 1, k_max_target);
        m_calm = 0;
    }
    store(packet.sequence, packet.frame);
    if (!packet.previous.empty() && packet.sequence > m_next) {
        store(packet.sequence - 1, packet.previous);
    }
}

JitterBuffer::Next JitterBuffer::next() {
    if (!m_playing) {
        const bool enough =
            !m_frames.empty() && m_frames.rbegin()->first - m_frames.begin()->first + 1 >= m_target;
        if (!enough) {
            // One made-up frame after real sound lets it fade instead of stopping abruptly.
            return Next{
                .kind = std::exchange(m_last_audible, false) ? Kind::Lost : Kind::Silence,
            };
        }
        m_playing = true;
        m_next = m_frames.begin()->first;
    }
    if (const auto found = m_frames.find(m_next); found != m_frames.end()) {
        m_current = std::move(found->second);
        m_frames.erase(found);
        ++m_next;
        ++m_counters.played;
        if (++m_calm >= k_calm_frames) {
            m_calm = 0;
            m_target = std::max(m_target - 1, k_min_target);
        }
        m_last_audible = true;
        return Next{
            .kind = Kind::Frame,
            .frame = m_current,
            .new_burst = std::exchange(m_new_burst, false),
        };
    }
    if (!m_frames.empty()) {
        // Later frames are here, so this one is lost, not late.
        ++m_next;
        ++m_counters.lost;
        m_last_audible = true;
        return Next{.kind = Kind::Lost, .new_burst = std::exchange(m_new_burst, false)};
    }
    // Nothing left: the burst ended, or the network is late. Wait for `m_target` frames again.
    m_playing = false;
    m_ran_dry = true;
    return Next{.kind = std::exchange(m_last_audible, false) ? Kind::Lost : Kind::Silence};
}

std::size_t JitterBuffer::depth() const noexcept {
    if (!m_playing || m_frames.empty()) {
        return 0;
    }
    return m_frames.rbegin()->first + 1 - m_next;
}

void JitterBuffer::start_burst(std::uint8_t burst) {
    m_burst = burst;
    m_frames.clear();
    m_next = 0;
    m_playing = false;
    m_new_burst = true;
    m_ran_dry = false;
}

void JitterBuffer::store(std::uint32_t sequence, std::span<const std::byte> frame) {
    if (m_frames.contains(sequence)) {
        return;
    }
    if (m_frames.size() >= k_capacity) {
        // Far ahead of playback (the player stalled): start again from the newest sound.
        m_frames.clear();
        m_playing = false;
        m_next = sequence;
    }
    m_frames.emplace(sequence, std::vector<std::byte>{frame.begin(), frame.end()});
}

} // namespace viewport::client

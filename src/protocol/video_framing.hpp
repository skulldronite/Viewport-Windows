// Splitting encoded frames into video datagram payloads, and putting them back together.
//
// The reassembler implements the "no queues" rule on the receiving side: it keeps at most a few
// frames in flight, hands out a frame the moment its last packet arrives, and discards any
// older, still-incomplete frame once a newer one is complete (that frame is late and useless).

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "protocol/video_packet.hpp"

namespace viewport::protocol {

/// Metadata shared by all packets of one encoded frame.
struct FrameInfo {
    std::uint32_t frame_number = 0;
    std::uint64_t capture_time_us = 0;
    std::uint32_t encode_duration_us = 0;
    bool keyframe = false;
};

/// Video datagram payloads (header + slice) for one encoded frame, in packet order. The frame
/// must be non-empty and at most k_max_frame_size bytes.
[[nodiscard]] std::vector<std::vector<std::byte>>
packetize_frame(const FrameInfo& info, std::span<const std::byte> encoded);

struct AssembledFrame {
    FrameInfo info;
    std::vector<std::byte> data;
    /// Frames between the previous delivered frame and this one that never completed.
    std::uint32_t frames_skipped = 0;
    /// The `now_us` given with the frame's first packet (0 if the caller gives no times).
    std::uint64_t first_packet_us = 0;
};

class FrameReassembler {
public:
    /// Frames being reassembled at once; anything older is dropped.
    static constexpr std::size_t k_max_frames_in_flight = 4;

    /// Accepts one video datagram payload. Returns a frame once all its packets have arrived.
    /// Packets that are malformed, duplicated, inconsistent or belong to an already delivered
    /// (or abandoned) frame are ignored. `now_us` (any clock) is kept from each frame's first
    /// packet, so the caller can see how long a frame took to arrive.
    [[nodiscard]] std::optional<AssembledFrame>
    add(std::span<const std::byte> payload, std::uint64_t now_us = 0);

    /// Packets ignored so far (malformed, duplicate, stale): a health statistic.
    [[nodiscard]] std::uint64_t ignored_packets() const noexcept { return m_ignored; }

    /// Packets that never arrived, counted when their frame was abandoned as incomplete (frames
    /// of which no packet arrived at all are not counted): a measure of network loss.
    [[nodiscard]] std::uint64_t lost_packets() const noexcept { return m_lost; }

private:
    struct PartialFrame {
        VideoPacketHeader header;
        std::vector<std::byte> data;
        std::vector<bool> received;
        std::uint16_t received_count = 0;
        std::uint64_t first_packet_us = 0;
    };

    [[nodiscard]] bool is_stale(std::uint32_t frame_number) const noexcept;
    [[nodiscard]] PartialFrame*
    find_or_create(const VideoPacketHeader& header, std::uint64_t now_us);
    void count_abandoned(const PartialFrame& frame) noexcept;

    std::vector<PartialFrame> m_partial;
    std::optional<std::uint32_t> m_last_delivered;
    std::uint64_t m_ignored = 0;
    std::uint64_t m_lost = 0;
};

} // namespace viewport::protocol

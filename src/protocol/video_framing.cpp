#include "protocol/video_framing.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "common/byte_io.hpp"
#include "protocol/constants.hpp"
#include "protocol/datagram.hpp"
#include "protocol/video_packet.hpp"

namespace viewport::protocol {

namespace {

[[nodiscard]] constexpr std::size_t packets_for(std::size_t frame_size) noexcept {
    return (frame_size + k_max_video_payload - 1) / k_max_video_payload;
}

/// True if frame `a` comes after frame `b`, allowing the 32-bit counter to wrap.
[[nodiscard]] constexpr bool is_newer(std::uint32_t a, std::uint32_t b) noexcept {
    return static_cast<std::int32_t>(a - b) > 0;
}

[[nodiscard]] constexpr std::size_t slice_size(const VideoPacketHeader& header) noexcept {
    const bool last = header.packet_index + 1U == header.packet_count;
    const std::size_t before = std::size_t{header.packet_index} * k_max_video_payload;
    return last ? header.frame_size - before : k_max_video_payload;
}

} // namespace

std::vector<std::vector<std::byte>>
packetize_frame(const FrameInfo& info, std::span<const std::byte> encoded) {
    if (encoded.empty() || encoded.size() > k_max_frame_size) {
        return {};
    }
    const std::size_t count = packets_for(encoded.size());
    std::vector<std::vector<std::byte>> packets;
    packets.reserve(count);
    for (std::size_t index = 0; index < count; ++index) {
        const auto slice = encoded.subspan(
            index * k_max_video_payload,
            std::min(k_max_video_payload, encoded.size() - (index * k_max_video_payload))
        );
        const VideoPacketHeader header{
            .frame_number = info.frame_number,
            .packet_index = static_cast<std::uint16_t>(index),
            .packet_count = static_cast<std::uint16_t>(count),
            .frame_size = static_cast<std::uint32_t>(encoded.size()),
            .capture_time_us = info.capture_time_us,
            .encode_duration_us = info.encode_duration_us,
            .keyframe = info.keyframe,
        };
        ByteWriter writer{k_video_packet_header_size + slice.size()};
        encode_video_packet_header(writer, header);
        writer.write_bytes(slice);
        packets.push_back(std::move(writer).take());
    }
    return packets;
}

void FrameReassembler::count_abandoned(const PartialFrame& frame) noexcept {
    m_lost += frame.header.packet_count - frame.received_count;
}

bool FrameReassembler::is_stale(std::uint32_t frame_number) const noexcept {
    return m_last_delivered.has_value() && !is_newer(frame_number, *m_last_delivered);
}

FrameReassembler::PartialFrame*
FrameReassembler::find_or_create(const VideoPacketHeader& header, std::uint64_t now_us) {
    const auto existing = std::ranges::find_if(m_partial, [&header](const PartialFrame& frame) {
        return frame.header.frame_number == header.frame_number;
    });
    if (existing != m_partial.end()) {
        const bool consistent = existing->header.frame_size == header.frame_size
                                && existing->header.packet_count == header.packet_count;
        return consistent ? &*existing : nullptr;
    }

    if (m_partial.size() == k_max_frames_in_flight) {
        const auto oldest = std::ranges::min_element(m_partial, [](const auto& a, const auto& b) {
            return is_newer(b.header.frame_number, a.header.frame_number);
        });
        if (!is_newer(header.frame_number, oldest->header.frame_number)) {
            return nullptr; // older than everything we are already assembling
        }
        count_abandoned(*oldest);
        m_partial.erase(oldest);
    }

    PartialFrame& frame = m_partial.emplace_back();
    frame.header = header;
    frame.data.resize(header.frame_size);
    frame.received.assign(header.packet_count, false);
    frame.first_packet_us = now_us;
    return &frame;
}

std::optional<AssembledFrame>
FrameReassembler::add(std::span<const std::byte> payload, std::uint64_t now_us) {
    ByteReader reader{payload};
    const auto header = decode_video_packet_header(reader);
    const auto slice = reader.read_remaining();
    if (!header || packets_for(header->frame_size) != header->packet_count
        || slice.size() != slice_size(*header) || is_stale(header->frame_number)) {
        ++m_ignored;
        return std::nullopt;
    }

    PartialFrame* frame = find_or_create(*header, now_us);
    if (frame == nullptr || frame->received.at(header->packet_index)) {
        ++m_ignored;
        return std::nullopt;
    }
    const std::size_t offset = std::size_t{header->packet_index} * k_max_video_payload;
    std::ranges::copy(slice, frame->data.begin() + static_cast<std::ptrdiff_t>(offset));
    frame->received.at(header->packet_index) = true;
    ++frame->received_count;
    if (frame->received_count != frame->header.packet_count) {
        return std::nullopt;
    }

    const std::uint32_t number = frame->header.frame_number;
    AssembledFrame assembled{
        .info =
            FrameInfo{
                .frame_number = number,
                .capture_time_us = frame->header.capture_time_us,
                .encode_duration_us = frame->header.encode_duration_us,
                .keyframe = frame->header.keyframe,
            },
        .data = std::move(frame->data),
        .frames_skipped = m_last_delivered ? number - *m_last_delivered - 1 : 0,
        .first_packet_us = frame->first_packet_us,
    };
    m_last_delivered = number;
    // This frame and every older one are done: delivered, or now too late to be useful.
    std::erase_if(m_partial, [this, number](const PartialFrame& partial) {
        if (is_newer(partial.header.frame_number, number)) {
            return false;
        }
        if (partial.header.frame_number != number) {
            count_abandoned(partial);
        }
        return true;
    });
    return assembled;
}

} // namespace viewport::protocol

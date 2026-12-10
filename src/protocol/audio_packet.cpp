#include "protocol/audio_packet.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "common/byte_io.hpp"
#include "protocol/constants.hpp"
#include "protocol/datagram.hpp"

namespace viewport::protocol {

// Two of the largest frames and the header fit one datagram.
static_assert(
    k_audio_packet_header_size + (2 * std::size_t{k_max_audio_frame_size})
    <= k_max_datagram_size - k_datagram_encryption_overhead
);

std::vector<std::byte> encode_audio_packet(const AudioPacket& packet) {
    ByteWriter writer{k_audio_packet_header_size + packet.frame.size() + packet.previous.size()};
    writer.write(packet.sequence);
    writer.write(packet.burst);
    writer.write(packet.capture_time_us);
    writer.write(static_cast<std::uint16_t>(packet.frame.size()));
    writer.write_bytes(packet.frame);
    writer.write_bytes(packet.previous);
    return std::move(writer).take();
}

std::optional<AudioPacket> decode_audio_packet(std::span<const std::byte> payload) {
    ByteReader reader{payload};
    const auto sequence = reader.read<std::uint32_t>();
    const auto burst = reader.read<std::uint8_t>();
    const auto capture_time = reader.read<std::uint64_t>();
    const auto frame_size = reader.read<std::uint16_t>();
    if (!sequence || !burst || !capture_time || !frame_size || *frame_size == 0
        || *frame_size > k_max_audio_frame_size) {
        return std::nullopt;
    }
    const auto frame = reader.read_bytes(*frame_size);
    if (!frame) {
        return std::nullopt;
    }
    const auto previous = reader.read_remaining();
    if (previous.size() > k_max_audio_frame_size) {
        return std::nullopt;
    }
    return AudioPacket{
        .sequence = *sequence,
        .burst = *burst,
        .capture_time_us = *capture_time,
        .frame = *frame,
        .previous = previous,
    };
}

} // namespace viewport::protocol

#include "protocol/input_packet.hpp"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "common/byte_io.hpp"
#include "protocol/input_events.hpp"

namespace viewport::protocol {

namespace {

/// True if `count` events starting at `first` keep their sequence numbers below 2^32.
[[nodiscard]] bool fits_sequence_space(std::uint32_t first, std::size_t count) noexcept {
    return count <= std::size_t{std::numeric_limits<std::uint32_t>::max() - first} + 1;
}

} // namespace

std::vector<std::byte> encode_input_packet(const InputPacket& packet) {
    ByteWriter writer{k_input_packet_header_size + (packet.events.size() * k_max_input_event_size)};
    writer.write(packet.first_sequence);
    writer.write(static_cast<std::uint8_t>(packet.events.size()));
    for (const InputEvent& event : packet.events) {
        encode_input_event(writer, event);
    }
    return std::move(writer).take();
}

std::optional<InputPacket> decode_input_packet(std::span<const std::byte> bytes) {
    ByteReader reader{bytes};
    const auto first = reader.read<std::uint32_t>();
    const auto count = reader.read<std::uint8_t>();
    if (!first || !count || *count == 0 || *count > k_max_input_events) {
        return std::nullopt;
    }
    if (!fits_sequence_space(*first, *count)) {
        return std::nullopt;
    }
    InputPacket packet{.first_sequence = *first, .events = {}};
    packet.events.reserve(*count);
    for (std::uint8_t index = 0; index < *count; ++index) {
        auto event = decode_input_event(reader);
        if (!event) {
            return std::nullopt;
        }
        packet.events.push_back(*event);
    }
    if (!reader.empty()) {
        return std::nullopt;
    }
    return packet;
}

std::vector<std::byte> encode_input_ack(const InputAck& ack) {
    ByteWriter writer{sizeof(ack.next_sequence)};
    writer.write(ack.next_sequence);
    return std::move(writer).take();
}

std::optional<InputAck> decode_input_ack(std::span<const std::byte> bytes) {
    ByteReader reader{bytes};
    const auto next = reader.read<std::uint32_t>();
    if (!next || !reader.empty()) {
        return std::nullopt;
    }
    return InputAck{.next_sequence = *next};
}

} // namespace viewport::protocol

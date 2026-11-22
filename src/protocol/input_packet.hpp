// Framing of input datagrams (DatagramType::Input) and their acknowledgements
// (DatagramType::InputAck).
//
// Input travels over UDP for latency, but no event may be lost: a lost key release would leave a
// key stuck on the host. So every event gets a sequence number, and each datagram repeats every
// event the host has not acknowledged yet. The host applies each sequence number once, in order,
// and answers with the next sequence number it expects. A lost datagram is therefore repaired by
// the very next one, with no retransmission timer on the critical path.
//
// Wire format (little-endian):
//   InputPacket  u32 first_sequence, u8 count (1..k_max_input_events), count events
//   InputAck     u32 next_sequence

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "protocol/datagram.hpp"
#include "protocol/input_events.hpp"

namespace viewport::protocol {

/// Most events one datagram carries. The client merges consecutive mouse moves, so this is only
/// reached when the host has stopped acknowledging.
inline constexpr std::size_t k_max_input_events = 128;

/// Largest encoded event (a mouse move: type, x, y) and the packet header.
inline constexpr std::size_t k_max_input_event_size = 5;
inline constexpr std::size_t k_input_packet_header_size = 5;

static_assert(
    k_input_packet_header_size + (k_max_input_events * k_max_input_event_size)
        <= k_max_datagram_size - k_datagram_encryption_overhead,
    "a full input packet must fit in one datagram"
);

struct InputPacket {
    std::uint32_t first_sequence = 0; ///< Sequence number of events.front().
    std::vector<InputEvent> events;   ///< 1..k_max_input_events, in sequence order.

    bool operator==(const InputPacket&) const = default;
};

struct InputAck {
    std::uint32_t next_sequence = 0; ///< Every event before this one has been applied.

    bool operator==(const InputAck&) const = default;
};

/// Serialises a packet. It must be valid: 1..k_max_input_events events and sequence numbers
/// that do not wrap past 2^32.
[[nodiscard]] std::vector<std::byte> encode_input_packet(const InputPacket& packet);

/// Parses a packet; std::nullopt for anything malformed, including trailing bytes.
[[nodiscard]] std::optional<InputPacket> decode_input_packet(std::span<const std::byte> bytes);

[[nodiscard]] std::vector<std::byte> encode_input_ack(const InputAck& ack);

[[nodiscard]] std::optional<InputAck> decode_input_ack(std::span<const std::byte> bytes);

} // namespace viewport::protocol

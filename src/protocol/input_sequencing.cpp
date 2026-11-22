#include "protocol/input_sequencing.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <variant>
#include <vector>

#include "protocol/input_events.hpp"
#include "protocol/input_packet.hpp"

namespace viewport::protocol {

bool InputOutbox::push(const InputEvent& event) {
    if (m_events.size() < k_capacity) {
        m_events.push_back(event);
        return true;
    }
    if (const auto* move = std::get_if<MouseMove>(&event)) {
        m_deferred_move = *move; // only the latest position matters
        return true;
    }
    return false;
}

std::optional<InputPacket> InputOutbox::packet() const {
    if (m_events.empty()) {
        return std::nullopt;
    }
    const auto count = std::min(m_events.size(), k_max_input_events);
    InputPacket packet{.first_sequence = m_first_sequence, .events = {}};
    packet.events.assign(
        m_events.begin(), std::next(m_events.begin(), static_cast<std::ptrdiff_t>(count))
    );
    return packet;
}

bool InputOutbox::acknowledge(const InputAck& ack) {
    // Unsigned distance: a stale acknowledgement (before m_first_sequence) wraps to a huge value
    // and is rejected together with acknowledgements of events never sent.
    const std::uint32_t applied = ack.next_sequence - m_first_sequence;
    if (applied == 0 || applied > m_events.size()) {
        return false;
    }
    m_events.erase(
        m_events.begin(), std::next(m_events.begin(), static_cast<std::ptrdiff_t>(applied))
    );
    m_first_sequence = ack.next_sequence;
    if (m_deferred_move && m_events.size() < k_capacity) {
        m_events.emplace_back(*m_deferred_move);
        m_deferred_move.reset();
    }
    return true;
}

std::vector<InputEvent> InputInbox::accept(const InputPacket& packet) {
    const std::uint32_t first = packet.first_sequence;
    // Unsigned distances: how far the packet starts before the next expected event.
    const std::uint32_t already_applied = m_next_sequence - first;
    if (already_applied > m_next_sequence) {
        return {}; // starts after the next expected event: a gap
    }
    if (already_applied >= packet.events.size()) {
        return {}; // nothing new (a duplicate or a late, reordered datagram)
    }
    std::vector<InputEvent> fresh{
        std::next(packet.events.begin(), static_cast<std::ptrdiff_t>(already_applied)),
        packet.events.end(),
    };
    m_next_sequence += static_cast<std::uint32_t>(fresh.size());
    return fresh;
}

} // namespace viewport::protocol

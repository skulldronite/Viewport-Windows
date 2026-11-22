// The reliability logic of input datagrams (see input_packet.hpp), free of sockets and threads.
//
// InputOutbox (client) numbers events and keeps every one until the host acknowledges it; each
// packet it builds repeats all of them. InputInbox (host) hands each sequence number to the
// injector exactly once, in order, whatever the network does to the datagrams.

#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <vector>

#include "protocol/input_events.hpp"
#include "protocol/input_packet.hpp"

namespace viewport::protocol {

class InputOutbox {
public:
    /// Events held while the host is not acknowledging (e.g. the network dropped out). Beyond
    /// this, new mouse moves only update a deferred position and other events are discarded;
    /// the session ends long before typing could fill it.
    static constexpr std::size_t k_capacity = 1024;

    /// Queues an event. Returns false if it had to be discarded (the outbox is full).
    bool push(const InputEvent& event);

    /// The datagram to send: the oldest unacknowledged events (up to k_max_input_events), or
    /// std::nullopt when everything has been acknowledged.
    [[nodiscard]] std::optional<InputPacket> packet() const;

    /// Drops every event the host has applied. Stale or impossible acknowledgements (from
    /// reordered or forged datagrams) change nothing and return false.
    bool acknowledge(const InputAck& ack);

    [[nodiscard]] std::size_t pending() const noexcept { return m_events.size(); }
    [[nodiscard]] bool empty() const noexcept { return m_events.empty(); }

private:
    std::uint32_t m_first_sequence = 0; ///< Sequence number of m_events.front().
    std::deque<InputEvent> m_events;
    std::optional<MouseMove> m_deferred_move; ///< Latest position while full.
};

class InputInbox {
public:
    /// Returns the events in `packet` that have not been applied yet, in order, and counts them
    /// as applied. A packet that starts after the next expected event (impossible from an honest
    /// client, which always resends from its oldest unacknowledged event) yields nothing.
    [[nodiscard]] std::vector<InputEvent> accept(const InputPacket& packet);

    /// What to tell the client: everything before this sequence number has been applied.
    [[nodiscard]] InputAck acknowledgement() const noexcept {
        return InputAck{.next_sequence = m_next_sequence};
    }

private:
    std::uint32_t m_next_sequence = 0;
};

} // namespace viewport::protocol

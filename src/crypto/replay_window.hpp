// Sliding-window replay protection for encrypted datagrams (the IPsec / WireGuard technique).
//
// UDP may drop, duplicate and reorder packets. The window accepts each counter at most once and
// tolerates reordering up to k_size packets back. Record a counter only after its datagram has
// authenticated, so forged packets cannot move the window.

#pragma once

#include <bitset>
#include <cstddef>
#include <cstdint>

namespace viewport::crypto {

class ReplayWindow {
public:
    /// How far behind the newest counter a datagram may arrive and still be accepted.
    static constexpr std::size_t k_size = 4096;

    /// True if `counter` has not been seen and is not too old. Records nothing.
    [[nodiscard]] bool is_acceptable(std::uint64_t counter) const;

    /// Records `counter` if acceptable; returns false (recording nothing) otherwise.
    bool accept(std::uint64_t counter);

private:
    /// Bit i is set when counter (m_highest - i) has been accepted.
    std::bitset<k_size> m_seen;
    std::uint64_t m_highest = 0;
    bool m_empty = true;
};

} // namespace viewport::crypto
